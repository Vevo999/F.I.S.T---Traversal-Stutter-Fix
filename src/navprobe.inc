// ---------------------------------------------------------------- [Profiler] MedirNavegacao (1.20.2)
// Worst game-thread stall left at area changes: when an area arrives while no AI navmesh is registered, the engine
// throws away its navigation octree and builds it again from every actor of every loaded level, in one frame
// (UNavigationSystemV1::ConditionalPopulateNavOctree). This only measures it: how long it takes, whether an octree
// was already there (then the rebuild may be redundant) and how many levels' worth of elements were waiting.
typedef bool (*NavPopulate_t)(uint8_t*); static NavPopulate_t o_NavPopulate;
static bool Hk_NavPopulate(uint8_t* s)
{
    void* tree = *(void**)(s + 0x2B8); int navs = *(int*)(s + 0x98); int pend = *(int*)(s + 0x270) - *(int*)(s + 0x29C);
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    bool r = o_NavPopulate(s);
    QueryPerformanceCounter(&b);
    static LONG n; if (InterlockedIncrement(&n) <= 200)
        Log("navigation: octree built again in %.1f ms (%s before, now %s; %d navmeshes registered, %d updates were waiting, needed: %s)",
            double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart), tree ? "one was there" : "none", *(void**)(s + 0x2B8) ? "there" : "none", navs, pend, r ? "yes" : "no");
    return r;
}
static void InstallNavProbe()
{
    if (!IniInt(L"Profiler", L"MedirNavegacao", 0)) return;
    static const uint8_t sig[] = { 0x48, 0x8B, 0xC4, 0x53, 0x41, 0x54, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x89, 0x68, 0x08, 0x33, 0xDB };
    uint8_t* p = g_base + 0x6288690;
    if (memcmp(p, sig, sizeof sig)) { Log("navigation: code differs from the analysed build, not measured"); return; }
    if (MH_CreateHook(p, (void*)Hk_NavPopulate, (void**)&o_NavPopulate) == MH_OK && MH_EnableHook(p) == MH_OK) Log("navigation: octree rebuilds are measured");
}
