// ---------------------------------------------------------------- synchronous loads on the game thread
// The game's own Blueprints (e.g. NPC_Spawner) sometimes load an asset and wait for it (StaticLoadObject ->
// FlushAsyncLoading): 30-45 ms stalls in the logs. This only measures and names them, so the next step can
// target them (pre-load list, or keeping them loaded if they come back).
typedef void* (*StaticLoadObject_t)(void*, void*, const wchar_t*, const wchar_t*, uint32_t, void*, bool, void*);
static StaticLoadObject_t o_StaticLoadObject;
static std::map<std::wstring, int>* g_syncLoads;
static CRITICAL_SECTION g_syncCs;
static int g_syncLines, g_syncMinMs = 3;
static volatile LONG g_inSyncLoad;

static void* Hk_StaticLoadObject(void* cls, void* outer, const wchar_t* name, const wchar_t* file, uint32_t flags, void* sandbox, bool recon, void* ctx)
{
    if (GetCurrentThreadId() != g_mainTid || g_inSyncLoad) return o_StaticLoadObject(cls, outer, name, file, flags, sandbox, recon, ctx);
    InterlockedExchange(&g_inSyncLoad, 1);
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    void* r = o_StaticLoadObject(cls, outer, name, file, flags, sandbox, recon, ctx);
    QueryPerformanceCounter(&b);
    InterlockedExchange(&g_inSyncLoad, 0);
    double ms = double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    if (ms >= g_syncMinMs && name && g_gameThreadPumping) {
        EnterCriticalSection(&g_syncCs);
        std::wstring k(name, wcsnlen(name, 300));
        int n = ++(*g_syncLoads)[k];
        bool show = g_syncLines < 300;
        if (show) ++g_syncLines;
        LeaveCriticalSection(&g_syncCs);
        if (show) Log("sync load: %.1f ms on the game thread waiting for '%ls'%s%s", ms, k.c_str(), r ? "" : " (not found)",
                      n > 1 ? " (AGAIN: it had been unloaded)" : "");
    }
    return r;
}

static void HookStaticLoadObject()
{
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    static const uint8_t expect[] = { 0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0xF8, 0xF7, 0xFF, 0xFF };
    uint8_t* fn = g_base + 0x47B3880;   // StaticLoadObject in the Steam build
    if (nt->FileHeader.TimeDateStamp != 0x63648FAE || memcmp(fn, expect, sizeof expect) != 0) { Log("loading: StaticLoadObject not found in this build, sync load report off"); return; }
    g_syncLoads = new std::map<std::wstring, int>;
    InitializeCriticalSection(&g_syncCs);
    if (MH_CreateHook(fn, (void*)Hk_StaticLoadObject, (void**)&o_StaticLoadObject) == MH_OK && MH_EnableHook(fn) == MH_OK)
        Log("loading: sync load report on (game thread waits of %d ms or more are named in the log)", g_syncMinMs);
}
