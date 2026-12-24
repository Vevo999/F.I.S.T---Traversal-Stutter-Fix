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
        int want = g_cuActive && g_resDeep ? g_deep : 0;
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
// -------------------------------------------------------------- [Colchao] AdiarEsvaziamento (1.20.6)
// In the middle of EVERY frame, right after visibility, the engine makes the render thread wait until the RHI thread has
// finished everything ("PostInitViews_FlushDel": the only place that frees released resources). The RHI thread is the one
// that holds finished frames until their moment on the screen, so no frame could really be prepared ahead of it, and the
// extra frame above had no effect. While the reserve is wanted that point is passed without waiting, and done in full
// once every N frames. Nothing is freed without the full wait: releases just happen up to N frames later.
extern "C" {
    uint8_t* g_flushRet; uint8_t* g_flushSkip; void* o_WaitDispatch;
    int FlushPoint(void* list); void Hk_WaitDispatch();
}
static int g_flushEvery; static LONG g_flSkipped, g_flDone; static double g_flWait, g_flWaitMax, g_flFree, g_flFreeMax;
typedef void (*WaitRhi_t)(void*); static WaitRhi_t o_WaitRhi;
static struct { uint32_t rva; LONG n; } g_waiters[16]; static volatile LONG g_deepNow;
asm(".text\n.globl Hk_WaitDispatch\nHk_WaitDispatch:\n"
    "  movq g_flushRet(%rip), %rax\n  cmpq %rax, (%rsp)\n  jne 1f\n"
    "  pushq %rcx\n  subq $32, %rsp\n  call FlushPoint\n  addq $32, %rsp\n  popq %rcx\n"
    "  testl %eax, %eax\n  jz 1f\n  movq g_flushSkip(%rip), %rax\n  movq %rax, (%rsp)\n  ret\n"
    "1: jmp *o_WaitDispatch(%rip)\n");
int FlushPoint(void* list)                                                       // render thread; 1 = the engine's flush is not needed any more
{
    static int run; static double next;
    double now = NowSec();
    if (now >= next) {
        if (next > 0 && g_flSkipped) {
            char w[256]; int k = 0; w[0] = 0;
            for (auto& e : g_waiters) if (e.n && k < 200) k += snprintf(w + k, sizeof w - k, " 0x%X x%ld", e.rva, e.n);
            Log("cushion: mid-frame wait postponed %ld times, done %ld times (waited %.1f ms at most, freeing %.2f ms on average, %.2f at most); other full waits meanwhile:%s",
                g_flSkipped, g_flDone, g_flWaitMax, g_flDone ? g_flFree / g_flDone : 0.0, g_flFreeMax, k ? w : " none");
        }
        g_flSkipped = g_flDone = 0; g_flWait = g_flWaitMax = g_flFree = g_flFreeMax = 0; memset(g_waiters, 0, sizeof g_waiters); next = now + 20;
    }
    bool want = g_cuActive && g_resFlush;
    g_deepNow = want;
    if (!want && !run) return 0;
    if (want && ++run < g_flushEvery) { ++g_flSkipped; return 1; }
    run = 0;
    ((WaitRhi_t)o_WaitDispatch)(list); o_WaitRhi(list); ((void (*)(void*, bool))(g_base + 0x54FC650))(list, true);
    double t = NowSec();
    ((void (*)())(g_base + 0x54E0080))(); ((void (*)(bool))(g_base + 0x54DFA60))(false);
    double e = NowSec(), a = (t - now) * 1000, b = (e - t) * 1000;
    ++g_flDone; g_flWait += a; g_flFree += b; if (a > g_flWaitMax) g_flWaitMax = a; if (b > g_flFreeMax) g_flFreeMax = b;
    return 1;
}
static void Hk_WaitRhi(void* list)
{
    if (g_deepNow) {
        uint32_t r = (uint32_t)((uint8_t*)__builtin_return_address(0) - g_base);
        if (r != 0x54DFAC2) for (auto& e : g_waiters) { if (!e.n) e.rva = r; if (e.rva == r) { ++e.n; break; } }   // 54DFAC2: the wait inside our own full flush
    }
    o_WaitRhi(list);
}
static void InstallFlushDelay()
{
    g_flushEvery = IniInt(L"Colchao", L"AdiarEsvaziamento", 0); if (g_flushEvery < 2 || !g_cuHooked) return; if (g_flushEvery > 64) g_flushEvery = 64;
    // mov rcx,r12 / call WaitForDispatch / mov rcx,r12 / call WaitForRHIThreadTasks / mov dl,1 / mov rcx,r12 / call WaitForTasks / call FlushResources / xor ecx,ecx / call FlushPendingDeletes
    static const uint8_t sig[] = { 0x49,0x8B,0xCC,0xE8,0xEF,0xE2,0x9B,0x00,0x49,0x8B,0xCC,0xE8,0xF7,0xE4,0x9B,0x00,0xB2,0x01,0x49,0x8B,0xCC,0xE8,0x3D,0xE9,0x9B,0x00,
                                   0xE8,0x68,0x23,0x9A,0x00,0x33,0xC9,0xE8,0x41,0x1D,0x9A,0x00,0x8B,0xD3 };
    if (memcmp(g_base + 0x4B3DCF9, sig, sizeof sig)) { Log("cushion: code differs from the analysed build, mid-frame wait kept"); return; }
    g_flushRet = g_base + 0x4B3DD01; g_flushSkip = g_base + 0x4B3DD1F;
    if (MH_CreateHook(g_base + 0x54FC200, (void*)Hk_WaitRhi, (void**)&o_WaitRhi) != MH_OK || MH_EnableHook(g_base + 0x54FC200) != MH_OK) return;
    if (MH_CreateHook(g_base + 0x54FBFF0, (void*)Hk_WaitDispatch, &o_WaitDispatch) == MH_OK && MH_EnableHook(g_base + 0x54FBFF0) == MH_OK)
        Log("cushion: mid-frame wait for the RHI thread only once every %d frames while an area loads", g_flushEvery);
}
static void InstallDeepReserve()
{
    g_deep = IniInt(L"Colchao", L"ReservaExtra", 0); if (g_deep <= 0) return; if (g_deep > 2) g_deep = 2;
    if (!g_cuHooked) return;
    if (!g_gateOn) g_gateFull = g_resDeep = g_resFlush = 1;
    uint8_t* p = g_base + 0x54DB340;
    static const uint8_t sig[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41, 0x54 };
    static const uint8_t tail[] = { 0xBE, 0x01, 0x00, 0x00, 0x00, 0x2B, 0x35 };   // mov esi,1 / sub esi,[index]
    if (memcmp(p, sig, sizeof sig) || memcmp(g_base + 0x54DB4D3, tail, sizeof tail)) { Log("cushion: code differs from the analysed build, no extra frame"); return; }
    if (MH_CreateHook(p, (void*)Hk_EndViewport, (void**)&o_EndViewport) == MH_OK && MH_EnableHook(p) == MH_OK)
        Log("cushion: up to %d more finished frame(s) in reserve while an area loads", g_deep);
}
