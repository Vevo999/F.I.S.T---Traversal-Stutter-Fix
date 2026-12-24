// ---------------------------------------------------------------- [Colchao] ReservaExtra (1.20.5)
// One more prepared frame while an area is crossed, so a longer stall is used up before it reaches the screen; the fps
// does not change. The engine keeps the render thread at most one frame ahead of the RHI thread (the one that waits for the
// screen): at the end of each frame it waits for the fence of the frame before, kept in a ring of two
// (FRHICommandList::EndDrawingViewport). While the reserve is wanted, the fence it is about to wait for is swapped for the
// one of an older frame. No fence is dropped: each one is waited for later or already completed when it is let go, and as
// soon as the crossing ends the newest one is waited for again. How far the GPU may lag is not touched.
// Cost: about one more interval of control delay (5 ms at 200 fps), only while the reserve is in use. The occlusion results
// have to be allowed to lag 2 frames ([Render] QuadrosDeOclusao), otherwise the render thread waits for them anyway.
typedef void (*EndViewport_t)(void*, void*, bool, bool); static EndViewport_t o_EndViewport;
static int g_deep; static LONG g_deepUsed;
static void FenceRelease(uint8_t* f)
{
    if (f && InterlockedExchangeAdd((volatile LONG*)(f + 0x48), -1) == 1) ((void (*)(void*))(g_base + 0x448A9F0))(f);
}
static void Hk_EndViewport(void* list, void* vp, bool present, bool vsync)     // render thread
{
    static uint8_t* held[4]; static int n;                                      // held[0] = oldest
    uint32_t idx = *(uint32_t*)(g_base + 0x8896BA4);
    if (*(g_base + 0x8895E96) && idx < 2) {                                     // RHI thread in use
        uint8_t** slot = (uint8_t**)(g_base + 0x8889C80) + (1 - idx);           // fence of the previous frame: waited for in the call below
        int want = g_cuActive && g_gateFull ? g_deep : 0;
        if (want || n) {
            if (*slot) { held[n++] = *slot; *slot = nullptr; }
            if (n > want) {                                                     // wait for the newest one that must be done by now
                int k = n - want - 1;                                           // the older ones complete before it
                *slot = held[k];
                uint8_t* old[4]; int m = 0; for (int i = 0; i < k; ++i) old[m++] = held[i];
                for (int i = k + 1; i < n; ++i) held[i - k - 1] = held[i];
                n = n - k - 1;
                o_EndViewport(list, vp, present, vsync);
                for (int i = 0; i < m; ++i) FenceRelease(old[i]);
            } else o_EndViewport(list, vp, present, vsync);
            if (want) ++g_deepUsed;
            static double next; double now = NowSec();
            if (now >= next) { if (next > 0 && g_deepUsed) Log("cushion: one more frame was kept in reserve for %ld frames", g_deepUsed); g_deepUsed = 0; next = now + 20; }
            return;
        }
    }
    o_EndViewport(list, vp, present, vsync);
}
static void InstallDeepReserve()
{
    g_deep = IniInt(L"Colchao", L"ReservaExtra", 0); if (g_deep <= 0) return; if (g_deep > 2) g_deep = 2;
    if (!g_cuHooked) return;
    if (!g_gateOn) g_gateFull = 1;
    uint8_t* p = g_base + 0x54DB340;
    static const uint8_t sig[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41, 0x54 };
    static const uint8_t tail[] = { 0xBE, 0x01, 0x00, 0x00, 0x00, 0x2B, 0x35 };   // mov esi,1 / sub esi,[index]
    if (memcmp(p, sig, sizeof sig) || memcmp(g_base + 0x54DB4D3, tail, sizeof tail)) { Log("cushion: code differs from the analysed build, no extra frame"); return; }
    if (MH_CreateHook(p, (void*)Hk_EndViewport, (void**)&o_EndViewport) == MH_OK && MH_EnableHook(p) == MH_OK)
        Log("cushion: up to %d more finished frame(s) in reserve while an area loads", g_deep);
}
