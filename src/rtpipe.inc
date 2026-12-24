// ---------------------------------------------------------------- [Render] TrocaRtNaReserva (1.21.1)
// The cause of most stalls that come without an area load when ray tracing is on (measured over four sessions: the late frame
// begins 0-8 ms after a new ray tracing pipeline is ready). Every material that comes into memory changes the list of ray
// tracing shaders, and the engine makes a new pipeline with it in the background, drawing with the previous one meanwhile
// (r.RayTracing.NonBlockingPipelineCreation). The first frame with the new one has to bind every object of the scene again:
// ~10 ms in one frame. It is known in advance, so here the engine is told "not ready yet" a little longer: the frame
// reserve is filled first and the change happens behind it. Several new pipelines in a row become one change.
// Only calls that the engine itself makes as non-blocking are held, which it makes only when the previous pipeline can be
// used; "not ready" is an answer it handles in every such call. The previous pipeline stays in the engine's cache and in use.
typedef void* (*GetRtPipeline_t)(void* list, uint8_t* init, uint32_t flags); static GetRtPipeline_t o_GetRtPipeline;
static double g_rtMax;                                     // longest wait for the reserve, s; 0 = off
struct RtSwitch {                                          // one per ray generation set (render thread only)
    uint64_t key = 0; void* cur = nullptr; double since = 0;
    // r: finished pipeline for the present materials, null = still being made. True = use r now
    bool Use(void* r, double now, bool filling, double filled, int ready, double maxWait)
    {
        if (!r) { if (since == 0) since = now; return false; }
        if (r == cur) { since = 0; return true; }
        if (since == 0) since = now;
        double w = now - since;
        bool full = filling && now - filled > 0.08 && ready >= 4;
        if (cur && !full && w < maxWait) return false;
        cur = r; since = 0; return true;
    }
};
static struct { LONG n, forced, held; double worst; } g_rtStat;
static void* Hk_GetRtPipeline(void* list, uint8_t* init, uint32_t flags)
{
    void* r = o_GetRtPipeline(list, init, flags);
    if ((uint8_t*)__builtin_return_address(0) != g_base + 0x4DE1CD7) return r;   // only the pipeline with the materials of the scene
    static RtSwitch sw[4]; static double full, next;
    uint64_t key = *(uint64_t*)(init + 8); RtSwitch* s = nullptr;
    for (auto& e : sw) if (e.key == key) { s = &e; break; }
    if (!s) { static int turn; s = &sw[turn++ & 3]; *s = RtSwitch(); s->key = key; }
    double now = NowSec();
    if (!(flags & 1) || !g_cuActive) { s->cur = r; s->since = 0; return r; }
    bool filling = g_gateFull != 0; if (!filling) full = 0; else if (full == 0) full = now;
    double since = s->since ? s->since : now; void* before = s->cur; int ready = g_cuReady;
    bool use = s->Use(r, now, filling, full, ready, g_rtMax);
    if (r != before) g_rtFillUntil = now + 0.1;            // being made or about to be used: keep the reserve filled
    if (use && r != before && before) {
        double w = (now - since) * 1000; ++g_rtStat.n; if (w > g_rtStat.worst) g_rtStat.worst = w; if (ready < 4) ++g_rtStat.forced;
        static int logs;
        if (logs++ < 150) Log("rt: new materials in use after %.0f ms (reserve %s, %d frames in a row ready early, %ld on their way)", w, filling ? "filled" : "not filled", ready, (long)(g_gateStarted - g_gateShown));
    } else if (!use && r) ++g_rtStat.held;
    if (now >= next) {
        if (next > 0 && g_rtStat.n) Log("rt: last 20 s %ld changes of the ray tracing pipeline (%ld without a full reserve, %.0f ms of wait at most, %ld frames drawn with the previous one)", g_rtStat.n, g_rtStat.forced, g_rtStat.worst, g_rtStat.held);
        g_rtStat = {}; next = now + 20;
    }
    return use ? r : nullptr;
}
static void InstallRtSwitch()
{
    int ms = IniInt(L"Render", L"TrocaRtNaReserva", 0); if (ms <= 0 || !g_cuHooked || !g_gateOn) return;
    g_rtMax = std::min(ms, 1000) / 1000.0;
    static const uint8_t sig[] = { 0x48,0x89,0x5C,0x24,0x18,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8D,0x6C,0x24,0xE0,0x48,0x81,0xEC,0x20,0x01,0x00,0x00 };
    // the caller: call / mov [rsp+68],rax / mov rbx,rax / test rax,rax / je (previous pipeline)
    static const uint8_t use[] = { 0x48,0x89,0x44,0x24,0x68,0x48,0x8B,0xD8,0x48,0x85,0xC0,0x74,0x31 };
    uint8_t* p = g_base + 0x54E0D50;
    if (memcmp(p, sig, sizeof sig) || memcmp(g_base + 0x4DE1CD7, use, sizeof use)) { Log("rt: code differs from the analysed build, nothing changed"); return; }
    if (MH_CreateHook(p, (void*)Hk_GetRtPipeline, (void**)&o_GetRtPipeline) == MH_OK && MH_EnableHook(p) == MH_OK)
        Log("rt: new materials enter the ray tracing once the frame reserve is full (%d ms at most)", ms);
}
