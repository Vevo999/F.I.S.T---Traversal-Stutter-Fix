// ---------------------------------------------------------------- [Render] TrocaRtNaReserva (1.21.1)
// The cause of most stalls that come without an area load when ray tracing is on (measured over four sessions: the late frame
// begins 0-8 ms after a new ray tracing pipeline is ready). Every material that comes into memory changes the list of ray
// tracing shaders, and the engine makes a new pipeline with it in the background, drawing with the previous one meanwhile
// (r.RayTracing.NonBlockingPipelineCreation). The first frame with the new one has to bind every object of the scene again:
// ~10 ms in one frame. It is known in advance, so here the engine is told "not ready yet" a little longer: the frame
// reserve is filled first and the change happens behind it. Several new pipelines in a row become one change.
//
// 1.21.2: most changes never took that path (1.21.1 test: ~27 changes, 4 seen here). When the engine asks for the new pipeline
// as a blocking call, the RHI thread stands still until it is made (~15 ms: the late frame begins right after it is ready), and
// the reserve cannot be asked for in advance. If this function has already handed out a pipeline for the same ray generation,
// miss and callable shaders, that call is made as a non-blocking one too and the pipeline in use is answered meanwhile. That is
// what the engine draws with by itself in the other case: objects with a material that is not in it get the default one.
// The caller never gets null from here: it takes the signature of every answer as "the last one used", so its own previous
// pipeline may be one that is still being made. The pipeline in use is looked up in the engine's cache every time, never kept
// by pointer (the cache may drop it); if it is gone, the engine's blocking call is made.
// 1.21.3: while an area loads, the materials change in every frame and the engine began a pipeline for each of these lists (20 in
// 0.16 s, up to 28 ms of a worker thread each, all but the last one useless). Now one is asked for only when the list has stayed
// the same for ~3 frames, or every 0.12 s while it keeps changing.
typedef void* (*GetRtPipeline_t)(void* list, uint8_t* init, uint32_t flags); static GetRtPipeline_t o_GetRtPipeline;
typedef void* (*FindRtPipeline_t)(const void* sig); static FindRtPipeline_t g_findRtPipeline;   // by signature; marks it as used
static volatile LONG g_rtBypass;                           // 1 = the engine's own way (reflection test)
static double g_rtMax;                                     // longest wait for the reserve, s; 0 = off
struct RtSig {                                             // start of the initializer = the engine's signature
    uint32_t payload; uint8_t indexing, pad[3]; uint64_t raygen, miss, hit, callable;
    bool Family(const RtSig& o) const { return payload == o.payload && indexing == o.indexing && raygen == o.raygen && miss == o.miss && callable == o.callable; }
};
static_assert(sizeof(RtSig) == 0x28, "signature");
struct RtSwitch {                                          // one per set of ray generation, miss and callable shaders (render thread only)
    RtSig sig{}; bool known = false; double since = 0;     // sig: pipeline in use
    uint64_t seen = 0, asked = 0; double seenAt = 0, waitFrom = 0;
    bool Settled(uint64_t hit, double now)                 // false = the list of materials is still changing, do not ask for a pipeline yet
    {
        if (hit == asked) return true;
        if (hit != seen) { seen = hit; seenAt = now; if (waitFrom == 0) waitFrom = now; }
        if (now - seenAt < 0.015 && now - waitFrom < 0.12) return false;
        asked = hit; waitFrom = 0; return true;
    }
    // ready: the pipeline for the present materials is finished. True = use it now
    bool Use(const RtSig& want, bool ready, double now, bool filling, double filled, int early, double maxWait)
    {
        if (known && want.hit == sig.hit) { since = 0; return ready; }
        if (since == 0) since = now;
        if (!ready) return false;
        bool full = filling && now - filled > 0.08 && early >= 4;
        if (known && !full && now - since < maxWait) return false;
        return true;
    }
    void Take(const RtSig& s) { sig = s; known = true; since = 0; asked = s.hit; waitFrom = 0; }
};
static struct { LONG n, forced, held, saved, skipped; double worst; } g_rtStat;
static bool RtPending(void* r)                             // handed out while still being made: the RHI thread will wait for it
{
    uint8_t* ev = r ? *(uint8_t**)((uint8_t*)r + 8) : nullptr;
    return ev && !((*(volatile uint64_t*)(ev + 8) >> 26) & 1);
}

// [Render] PrepararCausticasRt (1.21.6): the ray traced water caustics (game+0x4E2F8A0, FRayTracingWaterCausticsRGS) have a
// pipeline of their own, with one ray generation shader and one hit shader that never change. The engine makes it, as a blocking
// call, in the first frame with such water on the screen: 11.9 ms in the 1.21.5 test. Its contents are known from the start, so
// it is asked for here as a non-blocking call as soon as there is ray tracing, exactly as the engine describes it, and marked as
// used in every frame so that the cache does not drop it. The water then finds it ready.
static void* RtAsk(void* list, uint8_t* init, uint32_t flags, bool& asked);
struct RtFixed {
    struct List { void** p; int32_t n, pad; };
    struct Init { RtSig sig; uint8_t compute, pad[7]; void* base; List raygen, miss, hit, callable; uint8_t spare[0x40]; };
    static_assert(offsetof(Init, base) == 0x30 && offsetof(Init, raygen) == 0x38 && offsetof(Init, callable) == 0x68, "initializer");
    static constexpr uint64_t SEED = 0x4F1A08F64CAE0C3Dull;
    static uint64_t Hash(uint64_t h) { return SEED ^ ((SEED << 6) + h + (SEED >> 2) + 0x9E3779B9ull); }
    bool on = false, described = false, ready = false, compared = false; int tries = 0; double since = 0;
    void* shader[2]{}; RtSig sig{};
    static void* Shader(void* map, uint32_t type)          // permutation 0 of a global shader, as the RHI knows it
    {
        uint8_t* ref[2]{};
        ((void* (*)(void*, void*, void*, int))(g_base + 0x5514EF0))(map, ref, g_base + type, 0);
        if (!ref[0] || !ref[1] || !*(void**)(ref[1] + 0x10)) return nullptr;
        return ((void* (*)(void*, int))(g_base + 0x9024F0))(*(void**)(ref[1] + 0x10), *(int*)(ref[0] + 0xC4));
    }
    void Describe()
    {
        int platform = *(int*)(g_base + 0x8335500 + 3 * 4);  // feature level SM5, the only one with ray tracing here
        void* map = platform >= 0 && platform < 64 ? ((void* (*)(int))(g_base + 0x55145E0))(platform) : nullptr;
        if (map) { shader[0] = Shader(map, 0x88464B0); shader[1] = Shader(map, 0x88465C0); }
        if (!shader[0] || !shader[1]) { if (++tries >= 600) { on = false; Log("rt: the shaders of the water caustics were not found, their pipeline is not prepared"); } return; }
        sig = {}; sig.payload = 0x18;
        sig.raygen = Hash(*(uint64_t*)((uint8_t*)shader[0] + 0x18)); sig.hit = Hash(*(uint64_t*)((uint8_t*)shader[1] + 0x18));
        described = true;
    }
    void Frame(void* list)                                 // render thread, once per frame with ray tracing
    {
        if (!on) return;
        if (!described) { Describe(); if (!described) return; }
        if (ready && g_findRtPipeline(&sig)) return;
        if (ready) { ready = false; since = 0; }
        Init i{}; i.sig = sig; i.raygen = { &shader[0], 1, 0 }; i.hit = { &shader[1], 1, 0 };
        double now = NowSec(); if (since == 0) since = now;
        bool asked; if (!RtAsk(list, (uint8_t*)&i, 1, asked)) return;
        ready = true; static int logs;
        if (logs++ < 10) Log("rt: pipeline of the water caustics prepared in advance (%.0f ms in the background)", (now - since) * 1000);
    }
    void Compare(const RtSig& s)                           // the engine's own request for it
    {
        if (!described || compared) return;
        compared = true; Log("rt: first water with caustics, its pipeline %s", memcmp(&s, &sig, sizeof s) ? "is a different one from the prepared" : ready ? "was ready" : "was still being made");
    }
    void Install()
    {
        if (!IniInt(L"Render", L"PrepararCausticasRt", 0)) return;
        static const uint8_t pass[] = { 0x48,0x8B,0xC4,0x48,0x89,0x58,0x08,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8D };
        static const uint8_t raygen[] = { 0x4C,0x8D,0x05,0x84,0x6B,0xA1,0x03 }, hit[] = { 0x4C,0x8D,0x05,0x79,0x6C,0xA1,0x03 };
        static const uint8_t find[] = { 0x48,0x89,0x5C,0x24,0x18,0x48,0x89,0x6C,0x24,0x20,0x56,0x48,0x83,0xEC,0x30,0x8B,0x41,0x08 };
        static const uint8_t get[] = { 0x48,0x89,0x6C,0x24,0x18,0x48,0x89,0x74,0x24,0x20,0x41,0x56,0x48,0x83,0xEC,0x20,0x48,0x8B,0x41,0x40 };
        static const uint8_t maps[] = { 0x48,0x63,0xC1,0x48,0x8D,0x0D,0x26,0x6C,0x38,0x03,0x48,0x8B,0x04,0xC1,0xC3 };
        if (memcmp(g_base + 0x4E2F8A0, pass, sizeof pass) || memcmp(g_base + 0x4E2F925, raygen, sizeof raygen) || memcmp(g_base + 0x4E2F940, hit, sizeof hit) ||
            memcmp(g_base + 0x5514EF0, find, sizeof find) || memcmp(g_base + 0x9024F0, get, sizeof get) || memcmp(g_base + 0x55145E0, maps, sizeof maps)) {
            Log("rt: water caustics code differs from the analysed build, their pipeline is not prepared"); return;
        }
        on = true;
    }
};
static RtFixed g_rtWater;

// [Render] PreparoRtEmSegundoPlano (1.21.7): a new pipeline first compiles every shader that is not known yet, each one as a task.
// The engine puts those tasks on the high priority threads with the high task priority (0x6FF) even if the pipeline itself is
// made in the background, i.e. before the visibility and ray tracing tasks of the frame on the same threads. A new area brings
// ~66 of them, 3 ms each: all these threads were busy for 27 ms and the render thread stood still waiting for its own tasks
// (the two worst frames of the 1.21.6 test, 23.9 and 24.7 ms). Here they go to the background threads (0x8FF), as the pipeline.
// The pipeline waits for its shaders on such a background thread, so there must always be one free: never more than RT_MAX
// pipelines are asked for at the same time, and nothing is changed if the engine has fewer than RT_MAX + 3 of these threads.
// A blocking request waits on a normal thread and takes none of them.
static const int RT_MAX = 3;
struct RtAsked {                                           // pipelines asked for in the background and not finished (render thread only)
    RtSig sig[RT_MAX]{}; bool used[RT_MAX]{};
    template<class F> int Update(F pending) { int n = 0; for (int i = 0; i < RT_MAX; ++i) { if (used[i] && !pending(sig[i])) used[i] = false; n += used[i]; } return n; }
    bool Has(const RtSig& s) const { for (int i = 0; i < RT_MAX; ++i) if (used[i] && !memcmp(&sig[i], &s, sizeof s)) return true; return false; }
    void Add(const RtSig& s) { if (Has(s)) return; for (int i = 0; i < RT_MAX; ++i) if (!used[i]) { sig[i] = s; used[i] = true; return; } }
};
static RtAsked g_rtAsked; static bool g_rtBack; static LONG g_rtTurned;
static bool RtSigPending(const RtSig& s) { return RtPending(g_findRtPipeline(&s)); }
static void RtBackground()                                 // first request: the engine's threads exist by now
{
    static bool done; if (done) return; done = true;
    if (!IniInt(L"Render", L"PreparoRtEmSegundoPlano", 0)) return;
    static const uint8_t code[] = { 0xC7,0x41,0x08,0xFF,0x06,0x00,0x00 };
    uint8_t* p = g_base + 0x4A8ECC0; uint8_t* graph = *(uint8_t**)(g_base + 0x8703450);
    int sets = graph ? *(int*)(graph + 0x7C0) : 0, threads = graph ? *(int*)(graph + 0x7C4) : 0;
    if (memcmp(p, code, sizeof code) || sets != 3 || threads < RT_MAX + 3) { Log("rt: shaders of new pipelines stay on the high priority threads (%d sets of %d threads)", sets, threads); return; }
    DWORD old; if (!VirtualProtect(p + 4, 1, PAGE_EXECUTE_READWRITE, &old)) return;
    *(volatile uint8_t*)(p + 4) = 0x08;                    // one byte: a thread in here sees the old or the new number, both are valid
    VirtualProtect(p + 4, 1, old, &old); FlushInstructionCache(GetCurrentProcess(), p, sizeof code);
    g_rtBack = true; Log("rt: shaders of new pipelines are compiled on the background threads (%d of them), %d pipelines at a time", threads, RT_MAX);
}
// asks for a pipeline without waiting; null = not ready. False in 'asked' = too many at once, ask again in the next frame
static void* RtAsk(void* list, uint8_t* init, uint32_t flags, bool& asked)
{
    const RtSig& s = *(const RtSig*)init; asked = true;
    if (!g_rtBack || !(flags & 1)) return o_GetRtPipeline(list, init, flags);
    void* have = g_findRtPipeline(&s);
    if (!have && g_rtAsked.Update(RtSigPending) >= RT_MAX) { asked = false; ++g_rtTurned; return nullptr; }
    void* r = o_GetRtPipeline(list, init, flags);
    if (!have && !r) g_rtAsked.Add(s);
    return r;
}
static void* Hk_GetRtPipeline(void* list, uint8_t* init, uint32_t flags)
{
    uint8_t* from = (uint8_t*)__builtin_return_address(0);
    static volatile LONG waits;
    if (from != g_base + 0x4DE1CD7) {                      // only the pipeline with the materials of the scene is handled
        if (from == g_base + 0x4E2FAD4) g_rtWater.Compare(*(const RtSig*)init);
        void* r = o_GetRtPipeline(list, init, flags);
        if (g_cuActive && RtPending(r) && InterlockedIncrement(&waits) <= 40) Log("rt: the frame waits for a pipeline of game+0x%llX", (unsigned long long)(from - g_base));
        return r;
    }
    RtBackground();
    g_rtWater.Frame(list);
    if (g_rtBypass) {
        void* r = o_GetRtPipeline(list, init, flags);
        return r ? r : o_GetRtPipeline(list, init, 0);
    }
    static RtSwitch sw[4]; static double full, next; static int logs, turn;
    const RtSig& want = *(const RtSig*)init; RtSwitch* s = nullptr;
    for (auto& e : sw) if (e.known && e.sig.Family(want)) { s = &e; break; }
    void* cur = s ? g_findRtPipeline(&s->sig) : nullptr;   // before the call below: that one may clear old entries, not those used in this frame
    if (!cur) {                                            // nothing to draw with meanwhile: as the engine asks, but never null
        void* r = o_GetRtPipeline(list, init, 0);
        if (g_cuActive && RtPending(r) && logs++ < 150)
            Log("rt: the frame waits for the pipeline of the materials (%s)", s ? "the previous one left the cache" : "first one with these ray generation shaders");
        if (!s) s = &sw[turn++ & 3];
        s->Take(want); return r;
    }
    if (!g_cuActive) {                                     // menus and loading screens: the engine's own way
        bool asked; void* r = RtAsk(list, init, flags, asked);
        if (!r) return cur;
        s->Take(want); return r;
    }
    double now = NowSec();
    bool same = want.hit == s->sig.hit;
    if (!same && !s->Settled(want.hit, now)) { g_rtFillUntil = now + 0.1; ++g_rtStat.skipped; return cur; }
    bool asked; void* r = RtAsk(list, init, 1, asked);
    bool filling = g_gateFull != 0; if (!filling) full = 0; else if (full == 0) full = now;
    int early = g_cuReady;
    if (!same) {
        g_rtFillUntil = now + 0.1;                         // being made or about to be used: keep the reserve filled
        if (!(flags & 1)) { if (s->since == 0) ++g_rtStat.saved; }
    }
    bool use = s->Use(want, r != nullptr, now, filling, full, early, g_rtMax);
    if (use && !same) {
        double w = s->since ? (now - s->since) * 1000 : 0; ++g_rtStat.n; if (w > g_rtStat.worst) g_rtStat.worst = w; if (early < 4) ++g_rtStat.forced;
        if (logs++ < 150) Log("rt: new materials in use after %.0f ms (reserve %s, %d frames in a row ready early, %ld on their way)", w, filling ? "filled" : "not filled", early, (long)(g_gateStarted - g_gateShown));
    } else if (!use) ++g_rtStat.held;
    if (use) s->Take(want);
    if (now >= next) {
        if (next > 0 && (g_rtStat.n || g_rtStat.held)) Log("rt: last 20 s %ld changes of the ray tracing pipeline (%ld without a full reserve, %.0f ms of wait at most, %ld frames drawn with the previous one, %ld waits of the RHI thread avoided, %ld frames with the list still changing)", g_rtStat.n, g_rtStat.forced, g_rtStat.worst, g_rtStat.held, g_rtStat.saved, g_rtStat.skipped);
        g_rtStat = {}; next = now + 20;
    }
    return use ? r : cur;
}
static void InstallRtSwitch()
{
    int ms = IniInt(L"Render", L"TrocaRtNaReserva", 0); if (ms <= 0 || !g_cuHooked || !g_gateOn) return;
    g_rtMax = std::min(ms, 1000) / 1000.0;
    static const uint8_t sig[] = { 0x48,0x89,0x5C,0x24,0x18,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8D,0x6C,0x24,0xE0,0x48,0x81,0xEC,0x20,0x01,0x00,0x00 };
    // the caller: call / mov [rsp+68],rax / mov rbx,rax / test rax,rax / je (previous pipeline)
    static const uint8_t use[] = { 0x48,0x89,0x44,0x24,0x68,0x48,0x8B,0xD8,0x48,0x85,0xC0,0x74,0x31 };
    static const uint8_t find[] = { 0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9,0x33,0xFF,0x48,0x8D,0x0D };
    uint8_t* p = g_base + 0x54E0D50; g_findRtPipeline = (FindRtPipeline_t)(g_base + 0x54E1BD0);
    if (memcmp(p, sig, sizeof sig) || memcmp(g_base + 0x54E1BD0, find, sizeof find) || memcmp(g_base + 0x4DE1CD7, use, sizeof use)) { Log("rt: code differs from the analysed build, nothing changed"); return; }
    g_rtWater.Install();
    if (MH_CreateHook(p, (void*)Hk_GetRtPipeline, (void**)&o_GetRtPipeline) == MH_OK && MH_EnableHook(p) == MH_OK)
        Log("rt: new materials enter the ray tracing once the frame reserve is full (%d ms at most)", ms);
}
