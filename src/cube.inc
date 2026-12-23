// ---------------------------------------------------------------- [Render] reflection capture upload (1.15.20)
// When a new area streams in, UploadReflectionCapture_RenderingThread (0x4E4EBA0) writes each reflection capture
// into the cubemap array face by face, mip by mip. Every Lock and Unlock goes through the default
// Lock/UnlockTextureCubeFace_RenderThread (0x54EFA00 / 0x54F0CF0), which does a full ImmediateFlush(FlushRHIThread)
// each time = the render thread waits for the RHI thread dozens of times in one frame (20-35 ms traversal spikes).
// Inside that upload loop the render thread queues nothing between the calls (lock, memcpy, unlock), so after the
// first flush the RHI thread is already idle: the next flushes are skipped and GDynamicRHI's own
// RHILock/RHIUnlockTextureCubeFace (vtable 0x2D8 / 0x2E0) are called directly, exactly what the default code
// does right after its flush. Only while that function runs, only on its thread, only if the command list is
// still empty. Same data, same order: the image does not change.
typedef void* (*CubeLockRT_t)(void*, void*, void*, UINT, UINT, UINT, UINT, UINT*, bool);
typedef void (*CubeUnlockRT_t)(void*, void*, void*, UINT, UINT, UINT, bool);
typedef void* (*CubeLock_t)(void*, void*, UINT, UINT, UINT, UINT, UINT*, bool);
typedef void (*CubeUnlock_t)(void*, void*, UINT, UINT, UINT, bool);
typedef void (*UploadCap_t)(void*, void*, void*);
static CubeLockRT_t o_CubeLockRT; static CubeUnlockRT_t o_CubeUnlockRT; static UploadCap_t o_UploadCap;
static DWORD g_cubeTid; static void* g_cubeCmd; static bool g_cubeSynced;
static LONG64 g_cubeFlushes, g_cubeSkipped, g_cubeUploads; static double g_cubeMs, g_cubeWorstMs;


// 1.15.22 [Render] CubemapNaThreadRHI: the upload no longer waits for the RHI thread at all. Each write-only face lock
// gets a CPU buffer (FloatRGBA, CubemapSize >> mip pixels per row, read from FReflectionCaptureData at +0), and the
// unlock queues one RHI command (same layout as the engine's ALLOC_COMMAND: vtable, Next at +8; list CommandLink at +8,
// NumCommands at +0x14) that does the real Lock / copy / Unlock on the RHI thread, in order before any later draw.
// 1.16.1 CubemapNaFolga: with the frame cushion on, the RHI thread spends ~6 ms of every frame waiting for the slot of
// the finished frame. The queued faces are written during that wait (CubeParkWork), so the upload costs the frame
// nothing. A face not written by then is written by its own command, in order, before anything draws with it.
struct CubeCmd { void** vt; CubeCmd* next; void* tex; UINT face, arr, mip, w; uint8_t* buf; bool done; };
static CubeCmd* g_cubeQ[1024]; static unsigned g_cubeQr, g_cubeQw; static CRITICAL_SECTION g_cubeQcs;   // waiting faces, oldest first
static volatile LONG64 g_cubeBytes; static LONG64 g_cubeParked, g_cubeInOrder; static double g_cubeFaceMs = 0.2; static int g_cubeFolga;
static HANDLE g_cubeEvt; static void* volatile g_cubeKnownTex;   // cubemap array already in use (written in order before)
struct CubePend { void* tex; UINT face, arr, mip, w; uint8_t* buf; };
static CubePend g_cubePend[8]; static int g_cubeDefer = -1, g_cubeSize; static LONG64 g_cubeQueued, g_cubeRhiFail;
static void CubeWrite(CubeCmd* c)
{
    void* rhi = *(void**)(g_base + 0x8895E88);
    void** vt = rhi ? *(void***)rhi : nullptr;
    UINT stride = 0; uint8_t* dst = vt ? (uint8_t*)((CubeLock_t)vt[0x2D8 / 8])(rhi, c->tex, c->face, c->arr, c->mip, 1, &stride, false) : nullptr;
    if (dst) {
        UINT row = c->w * 8;
        for (UINT y = 0; y < c->w; ++y) memcpy(dst + (size_t)y * stride, c->buf + (size_t)y * row, row);
        ((CubeUnlock_t)vt[0x2E0 / 8])(rhi, c->tex, c->face, c->arr, c->mip, false);
    } else ++g_cubeRhiFail;
    c->done = true;
}
static void CubeCmdExec(CubeCmd* c, void* list, void* ctx)
{
    EnterCriticalSection(&g_cubeQcs);
    for (unsigned i = g_cubeQr; i != g_cubeQw; ++i) if (g_cubeQ[i & 1023] == c) { g_cubeQ[i & 1023] = nullptr; break; }
    while (g_cubeQr != g_cubeQw && !g_cubeQ[g_cubeQr & 1023]) ++g_cubeQr;
    if (!c->done) { CubeWrite(c); ++g_cubeInOrder; }
    g_cubeKnownTex = c->tex;
    LeaveCriticalSection(&g_cubeQcs);
    InterlockedExchangeAdd64(&g_cubeBytes, -(LONG64)c->w * c->w * 8);
    free(c->buf); free(c);
}
// RHI thread, while a finished frame waits for its slot. The GPU work of that frame was already sent.
static void CubeParkWork(double until)
{
    if (!g_cubeFolga || GetCurrentThreadId() != g_rhiTid) return;
    static HANDLE timer = PaceMakeTimer(nullptr);
    double end = until - 0.0008;               // the last part belongs to the precise wait of the slot
    for (double t = NowSec(); end - t > g_cubeFaceMs * 0.001; t = NowSec()) {
        CubeCmd* c = nullptr;
        EnterCriticalSection(&g_cubeQcs);
        while (g_cubeQr != g_cubeQw && !c) c = g_cubeQ[g_cubeQr++ & 1023];
        // a texture seen for the first time may still have its own setup commands queued: its faces go in order
        if (c && c->tex != g_cubeKnownTex) c = nullptr;
        else if (c) CubeWrite(c);
        bool more = g_cubeQr != g_cubeQw;
        LeaveCriticalSection(&g_cubeQcs);
        if (c) { ++g_cubeParked; double ms = (NowSec() - t) * 1000; g_cubeFaceMs = g_cubeFaceMs * 0.9 + (ms > 2 ? 2 : ms) * 0.1; }
        else if (!more) {                      // sleep until a face is queued or the slot is near
            LARGE_INTEGER due; due.QuadPart = -(LONGLONG)((end - t) * 1e7);
            HANDLE h[2] = { g_cubeEvt, timer };
            if (!timer || !SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0)) return;
            if (WaitForMultipleObjects(2, h, FALSE, 50) != WAIT_OBJECT_0) return;
        }
    }
}
static void* g_cubeCmdVt[1] = { (void*)CubeCmdExec };
static bool CubeDeferOk(void* cmd) { return g_cubeDefer == 1 && g_cubeTid == GetCurrentThreadId() && g_cubeSize > 0 && cmd; }

static inline bool CubeCanSkip(void* cmd)
{
    return g_cubeTid == GetCurrentThreadId() && g_cubeSynced && cmd == g_cubeCmd && *(const uint32_t*)((const uint8_t*)cmd + 0x14) == 0;
}
static void* Hk_CubeLockRT(void* rhi, void* cmd, void* tex, UINT face, UINT arr, UINT mip, UINT mode, UINT* stride, bool tail)
{
    if (CubeDeferOk(cmd) && mode == 1 && !tail && stride && (g_cubeSize >> mip) > 0) {
        for (auto& p : g_cubePend) if (!p.buf) {
            UINT w = (UINT)(g_cubeSize >> mip);
            p.buf = (uint8_t*)malloc((size_t)w * w * 8);
            if (!p.buf) break;
            p.tex = tex; p.face = face; p.arr = arr; p.mip = mip; p.w = w;
            *stride = w * 8;
            return p.buf;
        }
    }
    if (CubeCanSkip(cmd)) {
        ++g_cubeSkipped;
        void** vt = *(void***)rhi;
        return ((CubeLock_t)vt[0x2D8 / 8])(rhi, tex, face, arr, mip, mode, stride, tail);
    }
    void* r = o_CubeLockRT(rhi, cmd, tex, face, arr, mip, mode, stride, tail);
    if (g_cubeTid == GetCurrentThreadId()) { ++g_cubeFlushes; g_cubeSynced = true; g_cubeCmd = cmd; g_cubeKnownTex = tex; }
    return r;
}
static void Hk_CubeUnlockRT(void* rhi, void* cmd, void* tex, UINT face, UINT arr, UINT mip, bool tail)
{
    if (g_cubeDefer == 1) for (auto& p : g_cubePend) if (p.buf && p.tex == tex && p.face == face && p.arr == arr && p.mip == mip) {
        CubeCmd* c = (CubeCmd*)malloc(sizeof(CubeCmd));
        if (!c) { free(p.buf); p.buf = nullptr; return; }
        c->vt = g_cubeCmdVt; c->next = nullptr; c->tex = tex; c->face = face; c->arr = arr; c->mip = mip; c->w = p.w; c->buf = p.buf; c->done = false;
        p.buf = nullptr;
        InterlockedExchangeAdd64(&g_cubeBytes, (LONG64)c->w * c->w * 8);
        uint8_t* L = (uint8_t*)cmd;
        CubeCmd*** link = (CubeCmd***)(L + 8);
        **link = c; *link = &c->next; ++*(uint32_t*)(L + 0x14);
        if (g_cubeFolga && g_cuActive) {
            EnterCriticalSection(&g_cubeQcs);
            if (g_cubeQw - g_cubeQr < 1024) g_cubeQ[g_cubeQw++ & 1023] = c;
            LeaveCriticalSection(&g_cubeQcs);
            SetEvent(g_cubeEvt);
        }
        ++g_cubeQueued;
        return;
    }
    if (CubeCanSkip(cmd)) {
        ++g_cubeSkipped;
        void** vt = *(void***)rhi;
        ((CubeUnlock_t)vt[0x2E0 / 8])(rhi, tex, face, arr, mip, tail);
        return;
    }
    o_CubeUnlockRT(rhi, cmd, tex, face, arr, mip, tail);
    if (g_cubeTid == GetCurrentThreadId()) { ++g_cubeFlushes; g_cubeSynced = true; g_cubeCmd = cmd; }
}
static void Hk_UploadCap(void* scene, void* data, void* comp)
{
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    LONG64 f0 = g_cubeFlushes, s0 = g_cubeSkipped;
    { int sz = data ? *(const int*)data : 0; g_cubeSize = (sz >= 1 && sz <= 4096 && !(sz & (sz - 1))) ? sz : 0; }
    static int always = -1;
    if (always < 0) { always = IniInt(L"Render", L"CubemapNaThreadRHI", 0) ? 1 : 0; Log("cube: upload on the RHI thread %s ([Render] CubemapNaThreadRHI)", always ? "on" : "off"); }
    // at most 64 MB of faces waiting (a map start uploads hundreds of captures at once): above that, the direct path
    g_cubeDefer = (always || (g_cubeFolga && g_cuActive)) && g_cubeBytes < (64ll << 20) ? 1 : 0;
    g_cubeSynced = false; g_cubeCmd = nullptr; g_cubeTid = GetCurrentThreadId();
    o_UploadCap(scene, data, comp);
    g_cubeTid = 0; g_cubeSynced = false; g_cubeCmd = nullptr;
    for (auto& p : g_cubePend) if (p.buf) { free(p.buf); p.buf = nullptr; }   // a lock without its unlock (should not happen)
    QueryPerformanceCounter(&b);
    double ms = double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    ++g_cubeUploads; g_cubeMs += ms; if (ms > g_cubeWorstMs) g_cubeWorstMs = ms;
    static int nLog; if (ms >= 2.0 && nLog++ < 40)
        Log("cube: reflection capture upload %.1f ms (RHI flushes %lld, skipped %lld, queued to the RHI thread %lld, size %d)", ms, g_cubeFlushes - f0, g_cubeSkipped - s0, g_cubeQueued, g_cubeSize);
}
static void InstallCubeFix()
{
    InitializeCriticalSection(&g_cubeQcs); g_cubeEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_cubeFolga = g_cuHooked && IniInt(L"Render", L"CubemapNaFolga", 1);
    if (g_cubeFolga) Log("cube: with the cushion on, reflection captures are written while finished frames wait");
    if (!IniInt(L"Render", L"CubemapSemEspera", 1)) { Log("cube: reflection capture fix off ([Render] CubemapSemEspera=0)"); return; }
    uint8_t* up = g_base + 0x4E4EBA0; uint8_t* lk = g_base + 0x54EFA00; uint8_t* ul = g_base + 0x54F0CF0;
    // checked against this build: upload prologue 48 8B C4 4C 89 40 18, lock/unlock prologue 48 89 5C 24 08 48 89 6C 24 10
    static const uint8_t pu[] = { 0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x40, 0x18 }, pl[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10 };
    if (memcmp(up, pu, sizeof pu) || memcmp(lk, pl, sizeof pl) || memcmp(ul, pl, sizeof pl)) { Log("cube: code differs from the analysed build, fix off"); return; }
    bool ok = MH_CreateHook(lk, (void*)Hk_CubeLockRT, (void**)&o_CubeLockRT) == MH_OK
           && MH_CreateHook(ul, (void*)Hk_CubeUnlockRT, (void**)&o_CubeUnlockRT) == MH_OK
           && MH_CreateHook(up, (void*)Hk_UploadCap, (void**)&o_UploadCap) == MH_OK
           && MH_EnableHook(lk) == MH_OK && MH_EnableHook(ul) == MH_OK && MH_EnableHook(up) == MH_OK;
    Log("cube: reflection capture upload without repeated RHI flushes %s", ok ? "on" : "FAILED");
}
static void CubeReport()
{
    if (!g_cubeUploads) return;
    Log("cube: %lld reflection capture uploads, %.1f ms in all (worst %.1f ms), RHI flushes %lld, skipped %lld, faces queued to the RHI thread %lld (failed %lld): %lld written while frames waited, %lld in order, %.2f ms each",
        g_cubeUploads, g_cubeMs, g_cubeWorstMs, g_cubeFlushes, g_cubeSkipped, g_cubeQueued, g_cubeRhiFail, g_cubeParked, g_cubeInOrder, g_cubeFaceMs);
}
