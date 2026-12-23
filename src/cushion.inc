// ---------------------------------------------------------------- [Colchao] frame cushion (1.16.0)
// Every spike used to reach the screen because the game ran with an empty queue: Reflex and the frame limiter both
// made each frame start as late as possible, so a 20 ms stall was a 20 ms gap. The cushion turns that around:
//   1. the wait moves from the start of the game frame to the moment the finished frame goes to the screen
//      (FD3D12Viewport::PresentInternal, RHI thread), so the game and render threads work up to 2 frames ahead;
//   2. Reflex's sleep and the engine's limiter are skipped, r.GTSyncType=0 (the game thread does not wait for the RHI thread);
//   3. a stall uses up the finished frames while the screen keeps its interval, then the threads refill the cushion;
//   4. the game clock advances by the interval on the screen, not by the length of the game frame, so movement
//      stays even while the threads stall and catch up.
// 1.18.0 low delay ([Colchao] AtrasoMinimo=1): steps 1-3 only while an area loads. The rest of the time the game frame, and
// with it the reading of the controls, starts as late as it can and still make its slot (JitCore): no frames in reserve,
// so no added control delay beyond the ~1 ms margin, and a stall nothing announced is not hidden.
// The image does not change. Cost with the reserve always on: about 2 frames more input delay and a fixed fps (120 by default).
#include "cushion_core.h"
static int g_cuFree, g_cuFreeMax = 200, g_cuTravFps = 120, g_cuPkgs = 6;   // Fps=0: free fps, bigger cushion only while an area loads
static volatile LONG g_cuWant;                            // fps wanted right now (free mode)
static int g_cuOn, g_cuFps = 120, g_cuMin = 60; static bool g_cuHooked;
static CushionCore g_cu;
static volatile LONG g_cuActive, g_cuSeen, g_cuReflexSent;
static volatile LONG g_cuCur;
static volatile LONGLONG g_cuTickStart;                   // game thread working since (0 = it is waiting for the render thread)
static LONG g_cuStretched, g_cuSteps; static double g_cuFpsNow = 120, g_cuTop = 120;   // fps now, ceiling of this map
static HANDLE g_cuTimer;
static JitCore g_jit; static SRWLOCK g_jitLock = SRWLOCK_INIT;
static int g_jitOn; static long g_jitSeq, g_jitShown; static double g_jitNext;   // frames started / shown, slot of frame g_jitShown
static double g_jitFillUntil; static volatile LONG g_jitResync, g_jitFilled, g_jitTicks; static volatile LONG64 g_jitLateQpc;
static double g_cuDelay; static LONG g_cuDelayN;           // from the start of a game frame to its slot
// statistics of the last 20 seconds (RHI thread writes, except the g_cuSlow counter)
static uint32_t g_cuHist[1000]; static LONG g_cuN, g_cuLate; static double g_cuMax, g_cuHeld, g_cuLastShown, g_cuNextLog;
static volatile LONG g_cuSlow, g_cuAreas; static int g_cuLateLogs;

static void CuWaitUntil(double until)
{
    double left = until - NowSec();
    if (left > 0.0008 && g_cuTimer) {
        LARGE_INTEGER due; due.QuadPart = -(LONGLONG)((left - 0.0006) * 1e7);
        if (SetWaitableTimerEx(g_cuTimer, &due, 0, nullptr, nullptr, nullptr, 0)) WaitForSingleObject(g_cuTimer, 100);
    }
    while (NowSec() < until) YieldProcessor();
}

static HANDLE g_jitTimer; static int g_capLeft;            // reflection captures still to be handed over (cube.inc)
static void JitWait(double until)                          // game thread (its own timer)
{
    double left = until - NowSec();
    if (left > 0.0008 && g_jitTimer) {
        LARGE_INTEGER due; due.QuadPart = -(LONGLONG)((left - 0.0006) * 1e7);
        if (SetWaitableTimerEx(g_jitTimer, &due, 0, nullptr, nullptr, nullptr, 0)) WaitForSingleObject(g_jitTimer, 100);
    }
    while (NowSec() < until) YieldProcessor();
}

typedef LONG (*PresentInternal_t)(void*, int);
static PresentInternal_t o_PresentInternal;
static LONG Hk_PresentInternal(void* vp, int sync)
{
    InterlockedExchange(&g_cuSeen, 1);
    if (!g_cuActive) { g_cuLastShown = 0; return o_PresentInternal(vp, sync); }
    double now = NowSec();
    bool loading = g_cuFree && g_cuWant > 0 && g_cuWant < g_cuFpsNow;
    g_cu.Glide(1.0 / (loading ? (double)g_cuWant : g_cuFpsNow));
    AcquireSRWLockExclusive(&g_jitLock); g_jit.Arrived(g_jitShown, now); ReleaseSRWLockExclusive(&g_jitLock);
    double t = g_cu.Slot(now), t0 = now, slack = t - now;
    if (t > now) {
        CubeParkWork(t); CuWaitUntil(t); now = NowSec();
        // The game thread has been working on one frame for longer than an interval: a stall is under way. Share it:
        // this frame stays up to 40% longer on the screen instead of leaving the whole gap to one frame later
        LONGLONG ts = g_cuTickStart;
        if (g_cu.elastic && ts && now - double(ts - g_qpc0.QuadPart) / double(g_qpf.QuadPart) > 1.2 * g_cu.P) {
            double lim = t + 0.4 * g_cu.P;
            while (now < lim && g_cuTickStart == ts) { CuWaitUntil(std::min(lim, now + 0.00025)); now = NowSec(); }
            g_cu.Stretch(now - t); ++g_cuStretched;
        }
        g_cuHeld += (now - t0) * 1000;
    }
    double late = g_cu.Shown(now);
    {
        AcquireSRWLockExclusive(&g_jitLock);
        double d = now - g_jit.start[g_jitShown & 15]; if (d > 0 && d < 0.2) { g_cuDelay += d * 1000; ++g_cuDelayN; }
        ++g_jitShown; g_jitNext = g_cu.next;
        ReleaseSRWLockExclusive(&g_jitLock);
        // stalls come in groups: after one that got through, keep a reserve for a moment
        if (late > 0.003) { LARGE_INTEGER q; QueryPerformanceCounter(&q); InterlockedExchange64(&g_jitLateQpc, q.QuadPart); }
    }
    if (g_cuLastShown > 0) {
        double ms = (now - g_cuLastShown) * 1000;
        if (ms < 1000) {
            ++g_cuN; int b = (int)(ms * 10); ++g_cuHist[b > 999 ? 999 : b]; if (ms > g_cuMax) g_cuMax = ms;
            if (late > g_cu.P / 8) {
                ++g_cuLate;
                if (late > 0.002 && g_cuLateLogs++ < 200) Log("cushion: a stall got through, %.1f ms on the screen instead of %.1f", ms, g_cu.P * 1000);
            }
        }
    }
    g_cuLastShown = now;
    {   // adaptive fps, except while an area loads (the interval is wider on purpose then)
        double target = 1.0 / g_cuFpsNow;
        if (!loading && fabs(g_cu.P / target - 1) < 0.02) {
            double f = g_cu.Adapt(now, g_cuFpsNow, g_cuMin, g_cuTop, late, g_jitOn ? g_cu.P : slack);
            // with the low delay on, frames that miss their slot one after the other can also mean the frame count is off
            // (a game frame without a present): count again first, lower the fps only if that does not help
            static double lastSync = -100;
            if (f < g_cuFpsNow && g_jitOn && now - lastSync > 20) { lastSync = now; InterlockedExchange(&g_jitResync, 1); f = g_cuFpsNow; }
            if (f != g_cuFpsNow) {
                static int logs; ++g_cuSteps;
                if (logs++ < 60) Log("cushion: %.0f fps -> %.0f fps (%s)", g_cuFpsNow, f, f < g_cuFpsNow ? "too heavy here" : "room again");
                g_cuFpsNow = f; InterlockedExchange(&g_cuCur, (LONG)(f + 0.5));
            }
        }
    }
    if (now >= g_cuNextLog) {
        if (g_cuNextLog > 0 && g_cuN > 10) {
            auto pct = [](double p) { LONG want = (LONG)(g_cuN * p), a = 0; for (int i = 0; i < 1000; ++i) { a += g_cuHist[i]; if (a > want) return (i + 0.5) / 10; } return 100.0; };
            Log("cushion: last 20 s %ld frames on the screen at %ld fps, median %.2f ms, 99%% %.2f, 99.9%% %.2f, max %.1f ms; %ld slow game frames, %ld frames reached the screen late, finished frames waited %.1f ms on average, %ld areas loaded, %ld frames held a little longer to share a stall, %ld fps changes; control delay %.1f ms (start of the game frame to the screen), reserve filled in %ld of %ld frames",
                g_cuN, (long)g_cuCur, pct(.5), pct(.99), pct(.999), g_cuMax, (long)InterlockedExchange(&g_cuSlow, 0), g_cuLate, g_cuHeld / g_cuN, (long)InterlockedExchange(&g_cuAreas, 0), g_cuStretched, g_cuSteps,
                g_cuDelayN ? g_cuDelay / g_cuDelayN : 0.0, (long)InterlockedExchange(&g_jitFilled, 0), (long)InterlockedExchange(&g_jitTicks, 0));
        g_cuStretched = g_cuSteps = 0;
        }
        memset(g_cuHist, 0, sizeof g_cuHist); g_cuN = g_cuLate = 0; g_cuMax = g_cuHeld = g_cuDelay = 0; g_cuDelayN = 0; g_cuNextLog = now + 20;
    }
    return o_PresentInternal(vp, sync);
}

// UEngine::UpdateTimeAndHandleMaxTickRate: the engine measures the frame first, then the game gets the steady step
typedef void (*UpdateTime_t)(void*);
static UpdateTime_t o_UpdateTime;
static void Hk_UpdateTime(void* engine)
{
    o_UpdateTime(engine);
    if (!g_cuActive) return;
    double* dt = (double*)(g_base + 0x82FDAB0);      // FApp::DeltaTime
    double real = *dt;
    if (real > 1.5 * g_cu.P) InterlockedIncrement(&g_cuSlow);
    *dt = g_cu.GameStep(real, NowSec());
}

// Streamline's frame limit handler (Reflex sleep). true = the engine must not wait either
typedef bool (*MaxTick_t)(void*, float);
static MaxTick_t o_MaxTick;
static bool Hk_MaxTick(void* self, float fps)
{
    if (!g_cuActive) { InterlockedExchange(&g_cuReflexSent, 0); return o_MaxTick(self, fps); }
    if (!InterlockedExchange(&g_cuReflexSent, 1)) {
        // same call the game makes, with mode 0 (off), so the driver stops holding frames back
        struct { uint32_t mode, intervalUs; uint8_t markers, pad[7]; uint64_t zero; } c = { 0, 0, 1, {}, 0 };
        typedef bool (*SetConst_t)(uint32_t, const void*, uint32_t, uint32_t);
        bool ok = ((SetConst_t)(g_base + 0x9204D0))(3, &c, *(uint32_t*)(g_base + 0x8770688), 0);
        Log("cushion: Reflex off while the cushion is on (%s)", ok ? "accepted" : "not in use");
    }
    return true;
}

// GameThreadWaitForTask: the game thread is waiting for the render thread, not working
typedef void (*GtWait_t)(void*, void*, void*, void*);
static GtWait_t o_GtWait;
static void Hk_GtWait(void* a, void* b, void* c, void* d)
{
    bool gt = GetCurrentThreadId() == g_mainTid;
    if (gt) g_cuTickStart = 0;
    o_GtWait(a, b, c, d);
    if (gt) { LARGE_INTEGER t; QueryPerformanceCounter(&t); g_cuTickStart = t.QuadPart; }
}
static void CuSetCVar(const wchar_t* name, const wchar_t* v)
{
    void* cm = ConsoleManager(); void* c = cm ? FindCVar(cm, name) : nullptr;
    typedef void (*SetFn)(void*, const wchar_t*, uint32_t);
    if (c) ((SetFn)(*(void***)c)[kVtSet])(c, v, ECVF_SetByCode);
}
static bool CuFrameGen()
{
    void* cm = ConsoleManager(); void* c = cm ? FindCVar(cm, L"r.Streamline.DLSSG.Enable") : nullptr;
    if (!c) return false;
    typedef int* (*AsInt_t)(void*);
    int* v = ((AsInt_t)(*(void***)c)[0x58 / 8])(c);
    return v && *v > 0;
}

// game thread: wait until nothing is on its way to the screen, then number the frames again from there
static void JitSync(double quiet)
{
    double t0 = NowSec(), since = t0; long c = g_jitShown;
    while (NowSec() - since < quiet && NowSec() - t0 < 0.15) { JitWait(NowSec() + 0.0005); if (*(volatile long*)&g_jitShown != c) { c = g_jitShown; since = NowSec(); } }
    AcquireSRWLockExclusive(&g_jitLock); g_jitSeq = g_jitShown; ReleaseSRWLockExclusive(&g_jitLock);
}
// game thread, start of a game frame: decide when it may start (the controls are read right after this)
static void JitFrame(bool fresh)
{
    static int fails; static double lastFix = -100;
    double now = NowSec(), t0 = now, P = g_cu.P;
    if (fresh) { g_jit = JitCore(); g_jit.margin = IniInt(L"Colchao", L"ReservaMs", 1) / 1000.0; if (g_jit.margin < 0.0003) g_jit.margin = 0.0003; fails = 0; g_jitFillUntil = now + 1.5; JitSync(0.025); }
    else {
        long fly = g_jitSeq - *(volatile long*)&g_jitShown;
        bool off = fly < 0 || fly > 4;
        if (off || InterlockedExchange(&g_jitResync, 0)) {
            if (g_jitOn && now - lastFix > 2 && fails < 8) { lastFix = now; ++fails; JitSync(std::max(0.012, 1.5 * P)); Log("cushion: frames counted again (%ld in flight)", fly); }
            else if (off) { AcquireSRWLockExclusive(&g_jitLock); g_jitSeq = g_jitShown + (fly < 0 ? 0 : 2); ReleaseSRWLockExclusive(&g_jitLock); }
        }
    }
    long seq = g_jitSeq; bool held = false;
    if (g_jitOn) {
        LONG n = g_tcAlt ? *(volatile LONG*)(g_tcAlt + 0x2B4) : 0;
        LONG64 lq = g_jitLateQpc; double lateAt = lq ? double(lq - g_qpc0.QuadPart) / double(g_qpf.QuadPart) : -10;
        if (n > 0 || g_capLeft > 0) g_jitFillUntil = now + 1.0;
        if (now - lateAt < 0.5 && lateAt + 0.5 > g_jitFillUntil) g_jitFillUntil = lateAt + 0.5;
        InterlockedIncrement(&g_jitTicks);
        if (now < g_jitFillUntil) { g_jit.Fill(); InterlockedIncrement(&g_jitFilled); }
        else {
            g_jit.Drain(P);
            g_cuTickStart = 0;                 // waiting, not working
            while (now - t0 < 0.04) {
                AcquireSRWLockShared(&g_jitLock);
                double target = g_jitNext > 0 ? g_jit.Target(seq, g_jitShown, g_jitNext, P) : 0;
                ReleaseSRWLockShared(&g_jitLock);
                if (target <= now) break;
                held = true; JitWait(std::min(target, now + 0.002)); now = NowSec();
            }
        }
    }
    AcquireSRWLockExclusive(&g_jitLock);
    g_jit.start[seq & 15] = NowSec(); g_jit.held[seq & 15] = held; ++g_jitSeq;
    ReleaseSRWLockExclusive(&g_jitLock);
    LARGE_INTEGER t; QueryPerformanceCounter(&t); g_cuTickStart = t.QuadPart;
}

// game thread, start of every frame. true = the cushion paces the game, the old limiter stays out
static bool CushionFrame(bool gameplay)
{
    if (!g_cuHooked) return false;
    LARGE_INTEGER t; QueryPerformanceCounter(&t); g_cuTickStart = t.QuadPart;
    static bool decided, use; static int oldSync = -1;
    if (!gameplay) decided = false;
    else if (!decided && g_cuSeen) {
        decided = true; use = !CuFrameGen();
        if (!use) Log("cushion: frame generation is on, cushion off (it needs Reflex)");
        else {
            int hz = GameMonitorHz(), f = g_cuFree ? g_cuFreeMax : g_cuFps;
            if (hz >= 50 && f > hz * 95 / 100) f = hz * 95 / 100;
            if (g_cuActive) InterlockedExchange(&g_cuActive, 0);
            InterlockedExchange(&g_cuCur, f); InterlockedExchange(&g_cuWant, 0); g_cuFpsNow = g_cuTop = f; g_cu.Reset(f);
            Log("cushion: on, %s%d fps on the screen (monitor %d Hz), up to 2 finished frames in reserve", g_cuFree ? "free up to " : "", f, hz);
        }
    }
    bool want = gameplay && decided && use;
    if (want && g_cuFree) {   // an area starts loading -> glide to FpsTravessia, hold it 1 s after the last request, glide back
        static double until; static bool slow;
        double now = NowSec();
        LONG n = g_tcAlt ? *(volatile LONG*)(g_tcAlt + 0x2B4) : 0;
        if (n >= g_cuPkgs) until = now + 1.0;
        bool s = now < until;
        if (s != slow) { slow = s; if (s) InterlockedIncrement(&g_cuAreas); }
        InterlockedExchange(&g_cuWant, s ? g_cuTravFps : 0);
    }
    if (want != (g_cuActive != 0)) {
        if (want) {
            void* cm = ConsoleManager(); void* c = cm ? FindCVar(cm, L"r.GTSyncType") : nullptr;
            typedef int* (*AsInt_t)(void*);
            int* v = c ? ((AsInt_t)(*(void***)c)[0x58 / 8])(c) : nullptr; oldSync = v ? *v : 0;
            CuSetCVar(L"r.GTSyncType", L"0");
        } else {
            wchar_t b[8]; swprintf(b, 8, L"%d", oldSync < 0 ? 0 : oldSync); CuSetCVar(L"r.GTSyncType", b);
        }
        InterlockedExchange(&g_cuActive, want);
        if (!want) Log("cushion: off (menu or loading)");
        else JitFrame(true);
    } else if (want) JitFrame(false);
    return want;
}

// Menus: no cushion there, but the same fps ceiling (without it the game's own 200 fps cap decides)
static void CushionMenuPace()
{
    if (!g_cuHooked) return;
    static LONGLONG next; static int f;
    if (!f) {
        int hz = GameMonitorHz(); f = g_cuFree ? g_cuFreeMax : g_cuFps;
        if (hz >= 50 && f > hz * 95 / 100) f = hz * 95 / 100;
        Log("cushion: menu held at %d fps (monitor %d Hz)", f, hz);
    }
    LONGLONG period = g_qpf.QuadPart / f;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (t.QuadPart >= next || next > t.QuadPart + 2 * period) { next = t.QuadPart + period; return; }   // late: the grid restarts
    PreciseWaitUntil(next); next += period;
}

static void InstallCushion()
{
    g_cuOn = IniInt(L"Colchao", L"Ativar", 0);
    if (!g_cuOn) { Log("cushion: off ([Colchao] Ativar=0)"); return; }
    g_cuFps = IniInt(L"Colchao", L"Fps", 120); g_cuFree = g_cuFps == 0;
    g_cuTravFps = IniInt(L"Colchao", L"FpsTravessia", 120); if (g_cuTravFps < 60) g_cuTravFps = 60; if (g_cuTravFps > 200) g_cuTravFps = 200;
    g_cuFreeMax = IniInt(L"Colchao", L"FpsMaximo", 200); if (g_cuFreeMax < 60) g_cuFreeMax = 60; if (g_cuFreeMax > 480) g_cuFreeMax = 480;   // the game's own 200 fps cap is in the engine wait the cushion skips
    if (g_cuFps < 40) g_cuFps = 40; if (g_cuFps > 480) g_cuFps = 480;
    g_cuMin = IniInt(L"Colchao", L"FpsMinimo", 60); if (g_cuMin < 30) g_cuMin = 30;
    g_jitOn = IniInt(L"Colchao", L"AtrasoMinimo", 0);
    if (g_jitOn) Log("cushion: low control delay, frames in reserve only while an area loads");
    g_cu.elastic = IniInt(L"Colchao", L"Elastico", 1) != 0;
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    uint8_t* pr = g_base + 0x4AB5650; uint8_t* ut = g_base + 0x601EC00; uint8_t* mt = g_base + 0x918030;
    static const uint8_t bp[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xDB };
    static const uint8_t bu[] = { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xB1 };
    static const uint8_t bm[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9 };
    if (nt->FileHeader.TimeDateStamp != 0x63648FAE || memcmp(pr, bp, sizeof bp) || memcmp(ut, bu, sizeof bu) || memcmp(mt, bm, sizeof bm)) {
        Log("cushion: code differs from the analysed build, cushion off"); return;
    }
    bool hr = false; g_cuTimer = PaceMakeTimer(&hr); g_jitTimer = PaceMakeTimer(&hr);
    bool ok = MH_CreateHook(pr, (void*)Hk_PresentInternal, (void**)&o_PresentInternal) == MH_OK
           && MH_CreateHook(ut, (void*)Hk_UpdateTime, (void**)&o_UpdateTime) == MH_OK
           && MH_CreateHook(mt, (void*)Hk_MaxTick, (void**)&o_MaxTick) == MH_OK
           && MH_EnableHook(pr) == MH_OK && MH_EnableHook(ut) == MH_OK && MH_EnableHook(mt) == MH_OK;
    g_cuHooked = ok;
    static const uint8_t bw[] = { 0x4C, 0x8B, 0xDC, 0x53, 0x55, 0x56, 0x57, 0x48, 0x81, 0xEC, 0xB8 };
    uint8_t* gw = g_base + 0x5513F50;
    if (ok && g_cu.elastic && (memcmp(gw, bw, sizeof bw) || MH_CreateHook(gw, (void*)Hk_GtWait, (void**)&o_GtWait) != MH_OK || MH_EnableHook(gw) != MH_OK)) {
        g_cu.elastic = false; Log("cushion: game thread wait not found, stalls are not shared between frames");
    }
    if (ok && g_cuFree) Log("cushion: free fps, %d fps only while an area loads (%s)", g_cuTravFps, EnsureFlushHook() ? "loader watched" : "loader NOT found");
    Log("cushion: ready, starts with gameplay in DirectX 12 (%s)", ok ? "3 of 3 hooks" : "hooks FAILED, off");
}
