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

static inline bool CubeCanSkip(void* cmd)
{
    return g_cubeTid == GetCurrentThreadId() && g_cubeSynced && cmd == g_cubeCmd && *(const uint32_t*)((const uint8_t*)cmd + 0x14) == 0;
}
static void* Hk_CubeLockRT(void* rhi, void* cmd, void* tex, UINT face, UINT arr, UINT mip, UINT mode, UINT* stride, bool tail)
{
    if (CubeCanSkip(cmd)) {
        ++g_cubeSkipped;
        void** vt = *(void***)rhi;
        return ((CubeLock_t)vt[0x2D8 / 8])(rhi, tex, face, arr, mip, mode, stride, tail);
    }
    void* r = o_CubeLockRT(rhi, cmd, tex, face, arr, mip, mode, stride, tail);
    if (g_cubeTid == GetCurrentThreadId()) { ++g_cubeFlushes; g_cubeSynced = true; g_cubeCmd = cmd; }
    return r;
}
static void Hk_CubeUnlockRT(void* rhi, void* cmd, void* tex, UINT face, UINT arr, UINT mip, bool tail)
{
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
    g_cubeSynced = false; g_cubeCmd = nullptr; g_cubeTid = GetCurrentThreadId();
    o_UploadCap(scene, data, comp);
    g_cubeTid = 0; g_cubeSynced = false; g_cubeCmd = nullptr;
    QueryPerformanceCounter(&b);
    double ms = double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    ++g_cubeUploads; g_cubeMs += ms; if (ms > g_cubeWorstMs) g_cubeWorstMs = ms;
    static int nLog; if (ms >= 2.0 && nLog++ < 40)
        Log("cube: reflection capture upload %.1f ms (RHI flushes %lld, skipped %lld)", ms, g_cubeFlushes - f0, g_cubeSkipped - s0);
}
static void InstallCubeFix()
{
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
    Log("cube: %lld reflection capture uploads, %.1f ms in all (worst %.1f ms), RHI flushes %lld, skipped %lld",
        g_cubeUploads, g_cubeMs, g_cubeWorstMs, g_cubeFlushes, g_cubeSkipped);
}
