// ---------------------------------------------------------------- pre-warm (pre-aquecimento)
// Every texture, static mesh and material of the game (list FISTStutterFix_warm.txt, generated from the game's
// own pak index) is loaded once and kept in memory. Traversal then only links already-created GPU resources
// instead of creating hundreds of textures/meshes in the same frame (the 5-10k texture copy bursts in the logs).
// Done while the main menu is shown (a few ms per frame, menu stays responsive) and the rest behind the
// loading screen of the first gameplay map. Only the always-resident mips are created; high mips keep streaming.
static std::vector<std::wstring>* g_warm;
static size_t g_warmNext, g_warmOk, g_warmBad;
static int g_warmOn, g_warmBudgetMs = 0, g_warmPreMenuMs = 0, g_warmLevel = 2;   // 1 basic, 2 full
static bool g_warmMemStop;
static volatile LONG g_warmInMenu;
static double g_warmMs;

static bool WarmBatchSafe(const std::wstring& path);
// 1.15.28: only render data stays in the pre-warm (textures, materials, static meshes, lightmap/built data), like the
// 1.13 list that never crashed. Also left out now: A_ (animations: access violation in anim code from Blueprint),
// S_ (sounds: access violation on the audio mixer thread), SK_ (skeletal meshes pull in skeletons/physics/anim BPs).
static bool WarmRenderOnly(const std::wstring& path)
{
    size_t sl = path.rfind(L'/'); size_t dot = path.find(L'.', sl == std::wstring::npos ? 0 : sl);
    std::wstring n = path.substr(sl == std::wstring::npos ? 0 : sl + 1, dot == std::wstring::npos ? std::wstring::npos : dot - sl - 1);
    if (n.size() > 10 && n.compare(n.size() - 10, 10, L"_BuiltData") == 0) return true;
    static const wchar_t* ok[] = { L"T_", L"t_", L"TX_", L"MI_", L"M_", L"MF_", L"ML_", L"SM_" };
    for (const wchar_t* p : ok) { size_t k = wcslen(p); if (n.size() > k && n.compare(0, k, p) == 0) return true; }
    return false;
}

// 1.21.8 [Carregamento] PreAquecerMalhas=1: in this game S_ is not a sound but a static mesh of the scenery (~2,600: walls, floors,
// props), and Mesh_ one of the effects. The filter above left them out since 1.15.28 because of the name, so every new area loaded
// its own scenery while the player was already walking in: objects came into view late, and their ray tracing geometry was built
// at that moment. Only names inside the scenery and effect folders are taken, and what turns out not to be a static mesh when it
// is loaded is not kept.
static bool g_warmMeshes;
static void* g_warmMeshClass; static size_t g_warmMeshOk, g_warmMeshOther;
static bool WarmSceneMesh(const std::wstring& path)
{
    static const wchar_t* dirs[] = { L"/Game/Environment/", L"/Game/MarketplaceAssets/", L"/Game/FX_Effect/", L"/Game/Destructible/", L"/Game/Vehicle/", L"/Game/Interaction/" };
    bool in = false; for (const wchar_t* d : dirs) in = in || path.compare(0, wcslen(d), d) == 0;
    if (!in) return false;
    std::wstring l = path; for (auto& c : l) c = towlower(c);
    static const wchar_t* no[] = { L"skeleton", L"physics", L"anim", L"sound", L"montage", L"_setup", L"_loop", L"/textures/" };
    for (const wchar_t* w : no) if (l.find(w) != std::wstring::npos) return false;
    std::wstring n = l.substr(l.rfind(L'/') + 1);
    return n.compare(0, 2, L"s_") == 0 || n.compare(0, 5, L"mesh_") == 0 || (n.compare(0, 3, L"sm_") == 0 && !WarmRenderOnly(path));
}
static void WarmKeep(void* obj, const std::wstring& path)
{
    if (!obj) { ++g_warmBad; return; }
    void* cls = *(void**)((uint8_t*)obj + 0x10);           // UObject::ClassPrivate
    size_t sl = path.rfind(L'/');
    if (!g_warmMeshClass && path.compare(sl + 1, 3, L"SM_") == 0) g_warmMeshClass = cls;
    if (g_warmMeshes && !WarmRenderOnly(path)) {
        if (cls != g_warmMeshClass) { ++g_warmMeshOther; return; }
        ++g_warmMeshOk;
    }
    RootObject(obj); ++g_warmOk;
}

// 1.15.27: [Carregamento] PreAquecerSoDados=1 (default) keeps only plain data assets (textures, meshes, materials,
// anim sequences, sounds, built data) in the pre-warm. Blueprints/montages/anim BPs kept loaded and rooted from the
// list made the game crash later ("Could not find SuperStruct BP_Ability_NinjaFrog_Shuriken_C ..." on respawn,
// and an access violation in Blueprint/anim code); with the pre-warm off it never crashed.
static void WarmLoadList()
{
    bool onlyData = IniInt(L"Carregamento", L"PreAquecerSoDados", 1) != 0; unsigned skipped = 0; std::vector<std::wstring> meshes;
    g_warmMeshes = onlyData && IniInt(L"Carregamento", L"PreAquecerMalhas", 0) != 0;
    wchar_t path[MAX_PATH]; swprintf(path, MAX_PATH, L"%lsFISTStutterFix_warm.txt", g_dir);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) { Log("warm: FISTStutterFix_warm.txt not found, pre-warm off"); return; }
    DWORD sz = GetFileSize(f, nullptr), rd = 0;
    std::string buf(sz, '\0');
    ReadFile(f, &buf[0], sz, &rd, nullptr); CloseHandle(f);
    g_warm = new std::vector<std::wstring>;
    size_t p = 0;
    while (p < rd) {
        size_t e = buf.find('\n', p); if (e == std::string::npos) e = rd;
        std::string l = buf.substr(p, e - p); p = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.rfind("; END_BASIC", 0) == 0 && g_warmLevel < 2) break;
        if (l.size() < 8 || l[0] != '/') continue;
        std::wstring w(l.begin(), l.end());
        if (onlyData && !WarmRenderOnly(w)) { if (g_warmMeshes && WarmSceneMesh(w)) meshes.push_back(w); else ++skipped; continue; }
        g_warm->push_back(w);
    }
    g_warm->insert(g_warm->end(), meshes.begin(), meshes.end());   // last: by then an SM_ mesh has shown what a static mesh is
    if (!meshes.empty()) Log("warm: %u meshes of the scenery and effects are pre-warmed too", (unsigned)meshes.size());
    if (skipped) Log("warm: %u Blueprint/montage/other entries left out (only textures, materials, static meshes and built data are pre-warmed)", skipped);
    Log("warm: %u items in the pre-warm list (level %s)", (unsigned)g_warm->size(), g_warmLevel >= 2 ? "full" : "basic");
}

// safety: stop the pre-warm if the PC is running low on RAM or video memory
static bool WarmMemOk()
{
    MEMORYSTATUSEX ms = { sizeof ms }; GlobalMemoryStatusEx(&ms);
    ULONGLONG avail = ms.ullAvailPhys >> 20, total = ms.ullTotalPhys >> 20;
    if (avail < 3000 || avail < total / 6) { Log("warm: stopped early, only %llu MB of RAM free (of %llu MB)", avail, total); return false; }
    int use = 0, budget = 0; VramNow(use, budget);
    if (budget > 0 && use > budget * 80 / 100) { Log("warm: stopped early, video memory %d MB of %d MB available to the game", use, budget); return false; }
    return true;
}

// 1.15.19: only plain data assets go into a batch. A Blueprint requested in a batch can be created before its parent
// Blueprint class exists ("Could not find SuperStruct BP_MovePathway_C to create BP_MovingBG_C" = Fatal Error in
// 1.15.18). Those load one by one through StaticLoadObject, which was always safe.
static bool WarmBatchSafe(const std::wstring& path)
{
    size_t sl = path.rfind(L'/'); size_t dot = path.find(L'.', sl == std::wstring::npos ? 0 : sl);
    std::wstring n = path.substr(sl == std::wstring::npos ? 0 : sl + 1, dot == std::wstring::npos ? std::wstring::npos : dot - sl - 1);
    if (n.size() > 10 && n.compare(n.size() - 10, 10, L"_BuiltData") == 0) return true;
    static const wchar_t* ok[] = { L"T_", L"t_", L"TX_", L"MI_", L"M_", L"MF_", L"ML_", L"SM_", L"SK_", L"A_", L"S_", L"Mesh_" };
    for (const wchar_t* p : ok) { size_t k = wcslen(p); if (n.size() > k && n.compare(0, k, p) == 0) return true; }
    return false;
}

// loads entries until budgetMs is used (0 = all). Game thread only.
static void WarmStep(double budgetMs)
{
    if (!g_warm || g_warmNext >= g_warm->size() || !o_StaticLoadObject) return;
    static void* objCls; if (!objCls) objCls = ((void* (*)())(g_base + 0x47B6860))();
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    InterlockedExchange(&g_inSyncLoad, 1);
    static int batchN = -1; if (batchN < 0) batchN = IniInt(L"Carregamento", L"PreAquecerEmLote", 0) ? IniInt(L"Carregamento", L"PreAquecerLoteItens", 512) : 0;
    // 1.15.10 batch: the 1.15.7 trick (skipping the flush inside StaticLoadObject) crashed, because the engine then
    // falls back to its old blocking loader. Now the packages are requested the official way, through the loader's
    // own LoadPackage (FAsyncLoadingThread vtable slot 4, the same call LoadPackageAsync makes), one FlushLoading(-1)
    // waits for the whole batch, then StaticLoadObject only finds the objects already in memory and roots them.
    typedef int (*LoadPkgFn)(void*, const void*, const void*, const wchar_t*, void*, uint32_t, int32_t, int32_t, const void*);
    if (batchN > 0 && !g_tcAlt && g_warmNext < g_warm->size()) {   // one normal load makes the engine call FlushLoading -> loader found
        void* obj = o_StaticLoadObject(objCls, nullptr, (*g_warm)[g_warmNext++].c_str(), nullptr, 0x2010, nullptr, true, nullptr);
        if (obj) { RootObject(obj); ++g_warmOk; } else ++g_warmBad;
    }
    void** vt = g_tcAlt ? *(void***)g_tcAlt : nullptr;
    bool vtOk = vt && vt[10] == (void*)(g_base + 0x4605FA0) && vt[4] == (void*)(g_base + 0x460BD40);
    static int vtLogged; if (batchN > 0 && !vtOk && vtLogged < 2) { ++vtLogged; Log("warm: batch mode not available (loader %p, slot4 %llX, slot10 %llX), loading one by one", g_tcAlt, vt ? (unsigned long long)((uint8_t*)vt[4] - g_base) : 0ull, vt ? (unsigned long long)((uint8_t*)vt[10] - g_base) : 0ull); }
    if (batchN > 0 && vtOk && o_TcFlush && (budgetMs <= 0 || budgetMs >= 1000)) {
        LoadPkgFn loadPkg = (LoadPkgFn)vt[4];
        while (g_warmNext < g_warm->size()) {
            size_t s0 = g_warmNext, s1 = s0 + (size_t)batchN; if (s1 > g_warm->size()) s1 = g_warm->size();
            LARGE_INTEGER t0; QueryPerformanceCounter(&t0);
            for (size_t i = s0; i < s1; ++i) {
                const std::wstring& path = (*g_warm)[i];
                if (!WarmBatchSafe(path)) continue;   // Blueprints etc. load one by one in the pass below
                size_t dot = path.find(L'.'); std::wstring pkg = path.substr(0, dot);
                struct { const wchar_t* d; int32_t n, m; } fs = { pkg.c_str(), (int32_t)pkg.size() + 1, (int32_t)pkg.size() + 1 };
                alignas(16) uint8_t del[64] = {};   // empty completion delegate
                loadPkg(g_tcAlt, &fs, nullptr, nullptr, del, 0, -1, 0, nullptr);
            }
            o_TcFlush(g_tcAlt, -1);
            for (size_t i = s0; i < s1; ++i) {
                void* obj = o_StaticLoadObject(objCls, nullptr, (*g_warm)[i].c_str(), nullptr, 0x2010, nullptr, true, nullptr);
                WarmKeep(obj, (*g_warm)[i]);
            }
            g_warmNext = s1;
            { static int nb; LARGE_INTEGER t1; QueryPerformanceCounter(&t1); if (nb++ < 3) Log("warm: batch of %u in %.0f ms", (unsigned)(s1 - s0), double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(g_qpf.QuadPart)); }
            if (!WarmMemOk()) { g_warmMemStop = true; g_warmNext = g_warm->size(); break; }
            QueryPerformanceCounter(&b);
            if (budgetMs > 0 && double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart) >= budgetMs) break;
        }
    }
    while (g_warmNext < g_warm->size()) {
        void* obj = o_StaticLoadObject(objCls, nullptr, (*g_warm)[g_warmNext++].c_str(), nullptr, 0x2010, nullptr, true, nullptr);
        WarmKeep(obj, (*g_warm)[g_warmNext - 1]);
        if ((g_warmNext & 127) == 0 && !WarmMemOk()) { g_warmMemStop = true; g_warmNext = g_warm->size(); break; }
        QueryPerformanceCounter(&b);
        if (budgetMs > 0 && double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart) >= budgetMs) break;
    }
    InterlockedExchange(&g_inSyncLoad, 0);
    QueryPerformanceCounter(&b);
    g_warmMs += double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    if (g_warmNext >= g_warm->size())
    { Log("warm: done%s, %u loaded and kept in memory (%u not found), %.1f s of loading in total", (batchN > 0 && g_tcAlt) ? " (batch mode)" : "", (unsigned)g_warmOk, (unsigned)g_warmBad, g_warmMs / 1000.0);
      if (g_warmMeshes) Log("warm: %u of them meshes of the scenery and effects (%u others not kept)", (unsigned)g_warmMeshOk, (unsigned)g_warmMeshOther);
      int r, v; MemNow(r, v); Log("memory: after pre-warm the game uses %d MB RAM, %d MB video memory", r, v); }
}

// FURL::Map (FString at +0x28) -> short map name, or empty
static std::wstring UrlMap(void* url)
{
    if (!url) return L"";
    MEMORY_BASIC_INFORMATION mi;
    uint8_t* u = (uint8_t*)url;
    if (!VirtualQuery(u, &mi, sizeof mi) || mi.State != MEM_COMMIT) return L"";
    const wchar_t* s = *(const wchar_t**)(u + 0x28); int n = *(int*)(u + 0x30);
    if (!s || n <= 1 || n > 512 || !VirtualQuery(s, &mi, sizeof mi) || mi.State != MEM_COMMIT) return L"";
    return std::wstring(s, wcsnlen(s, n));
}

// 1.21.9: the time the player spends in the menu is used, so that little or nothing is left for the first loading screen (5.4 s of it
// in the 1.21.6 test, while the menu had been open for 44 s). Not in its first moments, and an item that took long is paid back
// with frames without any work, so the menu keeps its pace on average.
// 1.22.0 [Carregamento] PreAquecerSuaveNoMenu=1: in the 1.21.9 test the menu had ~45 frames of 16-35 ms, because each item was loaded
// with a blocking call that waits for the disk. In the menu the items are now requested from the loader in groups (the same call as
// LoadPackageAsync), which works in slices of 2 ms per frame, and only picked up once they are in memory. Only textures, materials,
// static meshes and built data are in the list; no Blueprint goes through here.
// 1.22.1: faster. The next group (256) is on its way while the previous one is picked up, and the slice grows to 5 ms while the menu
// keeps its pace (down to 1.5 ms after a late frame).
// 1.23.0: groups of 2048. In the 1.22.1 test 10,358 items took 7.7 s: the picking up was only 0.1 s of it, the loader ran dry at the
// end of each of the 40 small groups. The same slice per frame, so the menu keeps its pace.
struct WarmPipe {
    size_t ready = 0, asked = 0, goal = 0;                 // [next, ready) in memory, [ready, asked) on their way, up to goal in this group
    double from = 0;
    // what this frame may do: how many more items to request
    size_t Step(size_t next, size_t size, long loading, double now)
    {
        if (ready < next) ready = next;
        if (asked < ready) asked = ready;
        if (goal < asked) goal = asked;
        if (asked > ready && asked == goal && (loading <= 0 || now - from > 6.0)) ready = asked;   // the whole group is in memory
        if (asked == ready && ready - next <= 1024) goal = std::min(size, asked + 2048);
        size_t n = std::min<size_t>(goal - asked, 64); if (n) from = now;
        asked += n; return n;
    }
};
struct WarmSlice {
    double cur = 3.0, top = 5.0; int calm = 0, since = 0;
    bool Step(double ms, double normal)                    // true = changed
    {
        double was = cur; ++since;
        if (ms > normal * 1.35) { top = std::max(1.5, cur - 0.5); cur = std::max(1.5, cur - 1.0); calm = since = 0; }   // that much did not fit
        else if (++calm >= 10) { calm = 0; cur = std::min(top, cur + 0.5); }
        if (since >= 240) { since = 0; top = std::min(5.0, top + 0.5); }
        return cur != was;
    }
};
static double g_warmSliceNow;
static bool WarmSoft()                                     // false = not possible, the blocking way goes on
{
    static int on = -1; static WarmPipe pipe; static WarmSlice slice; static void* cLimit;
    if (on < 0) on = IniInt(L"Carregamento", L"PreAquecerSuaveNoMenu", 0);
    if (!on || !o_StaticLoadObject) return false;
    void** vt = g_tcAlt ? *(void***)g_tcAlt : nullptr;     // the loader is found at its first flush
    if (!vt || vt[10] != (void*)(g_base + 0x4605FA0) || vt[4] != (void*)(g_base + 0x460BD40)) { static bool said; if (!said) { said = true; Log("warm: loader not found, the menu keeps the blocking pre-warm"); } return false; }
    static bool first = true;
    if (first && g_cmSlot && *g_cmSlot) { first = false; cLimit = FindCVar(*g_cmSlot, L"s.AsyncLoadingTimeLimit"); Log("warm: in the menu the items are loaded without blocking, 1.5 to 5 ms per frame"); }
    if (slice.Step(g_tcLastMs, g_medianMs) || g_warmSliceNow == 0) {
        g_warmSliceNow = slice.cur;
        if (cLimit) { wchar_t b[16]; swprintf(b, 16, L"%.2f", slice.cur); ((void (*)(void*, const wchar_t*, uint32_t))(*(void***)cLimit)[kVtSet])(cLimit, b, ECVF_SetByCode); }
    }
    double now = NowSec();
    size_t at = std::max(pipe.asked, g_warmNext), n = pipe.Step(g_warmNext, g_warm->size(), *(volatile LONG*)(g_tcAlt + 0x2B4), now);
    typedef int (*LoadPkgFn)(void*, const void*, const void*, const wchar_t*, void*, uint32_t, int32_t, int32_t, const void*);
    for (size_t i = at; i < at + n; ++i) {
        const std::wstring& path = (*g_warm)[i]; if (!WarmBatchSafe(path)) continue;
        std::wstring pkg = path.substr(0, path.find(L'.'));
        struct { const wchar_t* d; int32_t n, m; } fs = { pkg.c_str(), (int32_t)pkg.size() + 1, (int32_t)pkg.size() + 1 };
        alignas(16) uint8_t del[64] = {};                  // empty completion delegate
        ((LoadPkgFn)vt[4])(g_tcAlt, &fs, nullptr, nullptr, del, 0, -1, 0, nullptr);
    }
    if (g_warmNext >= pipe.ready) return true;
    static void* objCls; if (!objCls) objCls = ((void* (*)())(g_base + 0x47B6860))();
    InterlockedExchange(&g_inSyncLoad, 1);
    while (g_warmNext < pipe.ready) {                      // already in memory: only found and kept
        void* obj = o_StaticLoadObject(objCls, nullptr, (*g_warm)[g_warmNext].c_str(), nullptr, 0x2010, nullptr, true, nullptr);
        WarmKeep(obj, (*g_warm)[g_warmNext]); ++g_warmNext;
        if ((g_warmNext & 127) == 0 && !WarmMemOk()) { g_warmMemStop = true; g_warmNext = g_warm->size(); break; }
        if ((NowSec() - now) * 1000 > 0.7) break;
    }
    InterlockedExchange(&g_inSyncLoad, 0);
    return true;
}
static void WarmFrame()   // from the game frame hook
{
    static double from, spent, worst; static int frames, owed;
    if (!g_warmOn || !g_warmInMenu || GetCurrentThreadId() != g_mainTid || !g_warm || g_warmNext >= g_warm->size()) return;
    double now = NowSec(); if (from == 0) from = now;
    if (now - from < 0.3) return;
    if (owed > 0) { --owed; return; }
    bool soft = WarmSoft(); if (!soft) WarmStep(g_warmBudgetMs);
    double ms = (NowSec() - now) * 1000; spent += ms; worst = std::max(worst, ms); ++frames;
    if (!soft && g_warmBudgetMs > 0) owed = std::min(20, (int)(ms / g_warmBudgetMs) - 1);
    static double next; bool done = g_warmNext >= g_warm->size();
    if (done || now >= next) {
        next = now + 5;
        Log("warm: in the menu for %.0f s, %u left (%.1f s of work in %d frames, %.0f ms at most in one)", now - from, (unsigned)(g_warm->size() - g_warmNext), spent / 1000, frames, worst);
    }
}
