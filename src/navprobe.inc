// ---------------------------------------------------------------- [Motor] MapaInimigosSemRepetir (1.20.3), [Profiler] MedirNavegacao (1.20.2)
// Worst game-thread stall left at area changes: when an area arrives while no AI navmesh is registered, the engine
// builds its navigation octree again from every actor of every loaded level (ConditionalPopulateNavOctree). In
// UNavigationSystemV1::PerformNavigationBoundsUpdate it does so TWICE in a row: once while it registers the navmesh of the
// new area, and again right after, throwing away the tree it has just finished (16.6 + 11.4 ms in one frame, measured).
// The second build is skipped when nothing can have changed: same frame, same tree still in place, same navmeshes, no
// update waiting. In any other case the engine does what it always did.
typedef bool (*NavPopulate_t)(uint8_t*); static NavPopulate_t o_NavPopulate; static bool g_navSkip, g_navLog;
static bool Hk_NavPopulate(uint8_t* s)
{
    void* tree = *(void**)(s + 0x2B8); int navs = *(int*)(s + 0x98); int pend = *(int*)(s + 0x270) - *(int*)(s + 0x29C);
    void* nav0 = navs > 0 ? **(void***)(s + 0x90) : nullptr; UINT64 frame = *(volatile UINT64*)(g_base + 0x8770688);
    static uint8_t* lSys; static void* lTree; static void* lNav; static int lNavs; static UINT64 lFrame; static LONG n;   // game thread only
    if (g_navSkip && tree && tree == lTree && s == lSys && frame == lFrame && navs == lNavs && nav0 == lNav && navs > 0 && pend == 0) {
        if (g_navLog && n++ < 200) Log("navigation: second octree build in the same frame skipped, nothing had changed");
        return true;
    }
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    bool r = o_NavPopulate(s);
    QueryPerformanceCounter(&b);
    lSys = s; lTree = r ? *(void**)(s + 0x2B8) : nullptr; lFrame = frame; lNavs = navs; lNav = nav0;
    if (g_navLog && n++ < 200)
        Log("navigation: octree built again in %.1f ms (%s before, now %s; %d navmeshes registered, %d updates were waiting, needed: %s)",
            double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart), tree ? "one was there" : "none", *(void**)(s + 0x2B8) ? "there" : "none", navs, pend, r ? "yes" : "no");
    return r;
}
static void InstallNavProbe()
{
    g_navSkip = IniInt(L"Motor", L"MapaInimigosSemRepetir", 0) != 0; g_navLog = IniInt(L"Profiler", L"MedirNavegacao", 0) != 0;
    if (!g_navSkip && !g_navLog) return;
    static const uint8_t sig[] = { 0x48, 0x8B, 0xC4, 0x53, 0x41, 0x54, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x89, 0x68, 0x08, 0x33, 0xDB };
    uint8_t* p = g_base + 0x6288690;
    if (memcmp(p, sig, sizeof sig)) { Log("navigation: code differs from the analysed build, nothing changed"); return; }
    if (MH_CreateHook(p, (void*)Hk_NavPopulate, (void**)&o_NavPopulate) == MH_OK && MH_EnableHook(p) == MH_OK) Log("navigation: octree %s", g_navSkip ? "is not built twice in the same frame" : "rebuilds are measured");
}
