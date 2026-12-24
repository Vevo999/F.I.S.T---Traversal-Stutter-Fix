// ---------------------------------------------------------------- enemy pre-load
// The spawners load each enemy class synchronously the moment it appears (30-45 ms stall each, first time).
// The list below comes from the game's own files (every enemy class in /Game/Blueprints/AI). They are all loaded
// once, right after the game's first map load (behind its loading screen), and marked "root" so the garbage
// collector never unloads them: every later spawn finds them already in memory.
typedef bool (*LoadMap_t)(void*, void*, void*, void*, void*);
static LoadMap_t o_LoadMap;
static volatile LONG g_preloadDone;
static int g_preloadOn = 1;

static void RootObject(void* obj)
{
    // FUObjectItem for UObject::InternalIndex (+0xC) in GUObjectArray (chunks of 65536 items of 0x18 bytes), flag RootSet = 1 << 30
    int32_t idx = *(int32_t*)((uint8_t*)obj + 0xC);
    int32_t num = *(int32_t*)(g_base + 0x87A8A1C);
    if (idx < 0 || idx >= num) return;
    uint8_t** chunks = *(uint8_t***)(g_base + 0x87A8A08);
    if (!chunks || !chunks[idx >> 16]) return;
    volatile LONG* flags = (volatile LONG*)(chunks[idx >> 16] + (idx & 0xFFFF) * 0x18 + 8);
    InterlockedOr(flags, 0x40000000);
}

static void PreloadEnemies()
{
    static wchar_t buf[65536];
    DWORD n = GetPrivateProfileSectionW(L"PreCarregar", buf, 65536, g_ini);
    if (!n) { Log("preload: no [PreCarregar] list in the ini"); return; }
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    int ok = 0, bad = 0;
    void* objCls = ((void* (*)())(g_base + 0x47B6860))();   // UObject::StaticClass(), as FSoftObjectPath::TryLoad passes it
    InterlockedExchange(&g_inSyncLoad, 1);       // keep these out of the sync-load report
    for (wchar_t* p = buf; *p; p += wcslen(p) + 1) {
        wchar_t* s = p; while (*s == L' ' || *s == L'\t') ++s;
        if (*s == L';' || *s == L'#' || !*s) continue;
        wchar_t* eq = wcschr(s, L'='); if (eq) s = eq + 1;   // "Name=path" or just "path"
        if (wcsncmp(s, L"/Game/", 6) != 0) continue;
        void* obj = o_StaticLoadObject(objCls, nullptr, s, nullptr, 0x2010 /*LOAD_NoWarn|LOAD_Quiet*/, nullptr, true, nullptr);
        if (obj) { RootObject(obj); ++ok; } else ++bad;
    }
    InterlockedExchange(&g_inSyncLoad, 0);
    QueryPerformanceCounter(&b);
    Log("preload: %d enemies/NPCs/music loaded and kept in memory (%d not found) in %.0f ms, behind the loading screen", ok, bad,
        double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart));
}

#include "warm.inc"
// ---------------------------------------------------------------- 1.15.11: post-load GC behind the loading screen
// After a map load UE asks for a full garbage collection on the FIRST gameplay frame (UWorld::bFullPurgeTriggered,
// UWorld+0xA4C, read by UWorld::ConditionalCollectGarbage 0x6002330): 40-52 ms spike right after every loading screen.
// It is run here instead, still behind the loading screen, and the world's request is then dropped once.
static bool(*o_TryGC)(uint32_t keepFlags, bool fullPurge);
static void(*o_CondGC)(uint8_t* world);
static volatile LONG g_gcSkipNext;
static int g_gcPostLoad = -1;
static void PostLoadGC()
{
    if (g_gcPostLoad < 0) g_gcPostLoad = IniInt(L"Carregamento", L"ColetaDeLixoNoLoading", 1);
    if (!g_gcPostLoad || !o_CondGC) return;
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    bool ok = o_TryGC(0, true);
    QueryPerformanceCounter(&b);
    if (ok) InterlockedExchange(&g_gcSkipNext, 240);
    Log("gc: full garbage collection behind the loading screen in %.1f ms%s", double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart), ok ? "" : " (engine busy, skipped)");
}
static void Hk_CondGC(uint8_t* w)
{
    // 1.15.13: the engine raises the request again at the end of the first frame (UWorld+0xA4C set at 0x6002508),
    // so the window is the first 240 frames after the load, not only the first call
    if (g_gcSkipNext > 0 && w && GetCurrentThreadId() == g_mainTid) {
        InterlockedDecrement(&g_gcSkipNext);
        if (w[0xA4C]) { static int n; if (n++ < 4) Log("gc: the engine asked for another full GC right after the load (already done behind the loading screen), skipped"); }
        // 1.15.14: also restart the GC timer (the 1.15.13 log showed 301 s in it right after the load -> 43 ms GC)
        w[0xA4C] = 0; *(float*)(w + 0xA48) = 0.f;
    }
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    uint8_t f1 = w ? w[0xA4C] : 0, f2 = w ? w[0xA4D] : 0; float t = w ? *(float*)(w + 0xA48) : 0.f;
    o_CondGC(w);
    QueryPerformanceCounter(&b);
    double ms = double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    static int nl; if (ms >= 8.0 && nl < 20) { ++nl; Log("gc: engine garbage collection %.1f ms on the game thread (full purge request %d, delay %d, %.1f s since last)", ms, f1, f2, t); }
}
static void HookPostLoadGC()
{
    static const uint8_t cg[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8B, 0x81, 0x40, 0x0A, 0x00, 0x00 };
    static const uint8_t tg[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57 };
    uint8_t* f1 = g_base + 0x6002330; uint8_t* f2 = g_base + 0x47432E0;
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != 0x63648FAE || memcmp(f1, cg, sizeof cg) || memcmp(f2, tg, sizeof tg)) { Log("gc: post-load GC move off (unknown build)"); return; }
    o_TryGC = (bool(*)(uint32_t, bool))f2;
    if (MH_CreateHook(f1, (void*)Hk_CondGC, (void**)&o_CondGC) == MH_OK && MH_EnableHook(f1) == MH_OK)
        Log("gc: post-load full GC moved behind the loading screen");
}

static void EarlyReset();                                   // earlyarea.inc
static bool Hk_LoadMap(void* eng, void* ctx, void* url, void* pending, void* err)
{
    std::wstring map = UrlMap(url);
    InterlockedExchange(&g_warmInMenu, 0);
    InterlockedExchange(&g_tcArmed, 0); EarlyReset();
    bool r = o_LoadMap(eng, ctx, url, pending, err);
    if (GetCurrentThreadId() != g_mainTid) return r;
    Log("map: %ls loaded%s", map.empty() ? L"(unknown)" : map.c_str(), r ? "" : " (failed)");
    if (r && g_preloadOn && o_StaticLoadObject && !InterlockedExchange(&g_preloadDone, 1))
        PreloadEnemies();
    if (r && g_warmOn && g_warm && g_warmNext < g_warm->size()) {
        bool menu = map.find(L"Lobby") != std::wstring::npos;
        bool entry = map.find(L"/Engine/") != std::wstring::npos || map.find(L"Entry") != std::wstring::npos;
        if (menu && g_warmPreMenuMs > 0) {
            { int r, v; MemNow(r, v); Log("memory: before pre-warm the game uses %d MB RAM, %d MB video memory", r, v); }
            Log("warm: main menu, up to %d ms before the menu is shown (%u left)", g_warmPreMenuMs, (unsigned)(g_warm->size() - g_warmNext));
            WarmStep(g_warmPreMenuMs);
            if (g_warmNext < g_warm->size() && g_warmBudgetMs < 0)
                Log("warm: menu shown, the other %u finish behind the first gameplay loading screen (no warm in the menu)", (unsigned)(g_warm->size() - g_warmNext));
            else if (g_warmNext < g_warm->size()) {
                if (g_warmBudgetMs == 0) g_warmBudgetMs = 4;
                InterlockedExchange(&g_warmInMenu, 1);
                Log("warm: menu shown, the other %u continue %d ms per frame in the menu (the rest behind the loading screen)", (unsigned)(g_warm->size() - g_warmNext), g_warmBudgetMs);
            }
        }
        else if (menu && g_warmBudgetMs == 0) { Log("warm: main menu, loading everything before the menu is shown (%u left)", (unsigned)(g_warm->size() - g_warmNext)); WarmStep(0); }
        else if (menu && g_warmBudgetMs > 0) { InterlockedExchange(&g_warmInMenu, 1); Log("warm: main menu, pre-warming a few ms per frame (%u left)", (unsigned)(g_warm->size() - g_warmNext)); }
        else if (!entry) { Log("warm: gameplay map, finishing the pre-warm behind the loading screen (%u left)", (unsigned)(g_warm->size() - g_warmNext)); WarmStep(0); }
    }
    if (r && !map.empty() && map.find(L"Lobby") == std::wstring::npos && map.find(L"Entry") == std::wstring::npos && map.find(L"/Engine/") == std::wstring::npos)
    { PostLoadGC(); InterlockedExchange(&g_tcArmed, 1); }   // traversal cap only in gameplay
    return r;
}

static void HookLoadMap()
{
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    static const uint8_t expect[] = { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0x80, 0xFD, 0xFF, 0xFF };
    uint8_t* fn = g_base + 0x6013B30;   // UEngine::LoadMap in the Steam build
    if (!o_StaticLoadObject || nt->FileHeader.TimeDateStamp != 0x63648FAE || memcmp(fn, expect, sizeof expect) != 0) { Log("preload: off (needs the Steam 1.200.002 build)"); return; }
    if (MH_CreateHook(fn, (void*)Hk_LoadMap, (void**)&o_LoadMap) == MH_OK && MH_EnableHook(fn) == MH_OK)
    { Log("preload: on, enemies are loaded after the first map load"); HookPostLoadGC(); }
}
