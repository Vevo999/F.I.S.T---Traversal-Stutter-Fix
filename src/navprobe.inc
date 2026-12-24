// ---------------------------------------------------------------- [Motor] MapaInimigosSemRepetir (1.20.3), [Profiler] MedirNavegacao (1.20.2)
// Worst game-thread stall left at area changes: when an area arrives while no AI navmesh is registered, the engine
// builds its navigation octree again from every actor of every loaded level (ConditionalPopulateNavOctree). In
// UNavigationSystemV1::PerformNavigationBoundsUpdate it does so TWICE in a row: once while it registers the navmesh of the
// new area, and again right after, throwing away the tree it has just finished (16.6 + 11.4 ms in one frame, measured).
// The second build is skipped when nothing can have changed: same frame, same tree still in place, same navmeshes, no
// update waiting. In any other case the engine does what it always did.
// [Motor] MapaInimigosAosPoucos (1.21.5): the first build is no longer done in one frame either. Its cost (~15 ms) is copying
// the collision geometry of every object. The engine can postpone that per object (its own "lazy" gathering): while the tree
// is built in gameplay each object only gets a note that its geometry is missing, and the game thread fills them in over the
// next frames, kNavBudgetMs per frame. Until all are filled the engine's own pause flag holds the navmesh build, so no
// background task ever sees an unfinished object. Same tree, same navmesh, a few frames later.
// Object data (FNavigationRelevantData): +0xC0 owner, +0xC8 bits: 1 geometry missing, 2 modifiers missing, 8 gathered in slices.
struct NavItem { uint8_t* data; volatile LONG* ref; };     // ref: shared reference controller, strong count +8, weak +0xC
typedef void (*NavTick_t)(uint8_t*, float); typedef void (*NavAddNode_t)(uint8_t*, void*, void*, void*, uint8_t*); typedef void (*NavDemand_t)(uint8_t*, uint8_t*);
static NavTick_t o_NavTick; static NavAddNode_t o_NavAddNode; static NavDemand_t o_NavDemand;
static bool g_navLazy, g_navFill; static std::vector<NavItem> g_navQ; static size_t g_navPos; static uint8_t* g_navSys; static void* g_navTree;
static int g_navFrames; static double g_navWork, g_navWorst; static LARGE_INTEGER g_navT0; static SRWLOCK g_navLock = SRWLOCK_INIT;
static const double kNavBudgetMs = 1.5;
static double NavMs(LARGE_INTEGER a) { LARGE_INTEGER b; QueryPerformanceCounter(&b); return double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart); }
static void NavRelease(volatile LONG* rc)
{
    if (InterlockedDecrement(rc + 2)) return;
    void** vt = *(void***)rc; ((void (*)(void*))vt[0])((void*)rc);
    if (!InterlockedDecrement(rc + 3)) ((void (*)(void*, int))vt[1])((void*)rc, 1);
}
static void NavDrop() { for (size_t i = g_navPos; i < g_navQ.size(); ++i) NavRelease(g_navQ[i].ref); g_navQ.clear(); g_navPos = 0; }
static void Hk_NavDemand(uint8_t* sys, uint8_t* data)      // never two threads filling the same object
{
    AcquireSRWLockExclusive(&g_navLock); o_NavDemand(sys, data); ReleaseSRWLockExclusive(&g_navLock);
}
static void Hk_NavAddNode(uint8_t* tree, void* obj, void* iface, void* box, uint8_t* el)
{
    // objects that choose their own mode (landscape) keep it
    if (!g_navFill || GetCurrentThreadId() != g_mainTid || tree[0xF8] != 1 || !iface || ((uint8_t (*)(void*))(*(void***)iface)[6])(iface)) { o_NavAddNode(tree, obj, iface, box, el); return; }
    tree[0xF8] = 2;                                        // lazy for this object only
    o_NavAddNode(tree, obj, iface, box, el);
    tree[0xF8] = 1;
    uint8_t* d = *(uint8_t**)(el + 0x20); LONG* rc = *(LONG**)(el + 0x28); if (!d || !rc) return;
    uint32_t& bits = *(uint32_t*)(d + 0xC8); if (!(bits & 3)) return;
    uint32_t geo = bits & 1; bits &= ~9u;                  // areas and links right now (cheap), all of the geometry later
    if (bits & 2) Hk_NavDemand(g_navSys, d);
    if (!geo) return;
    bits |= 1; InterlockedIncrement(rc + 2); g_navQ.push_back({ d, rc });
}
static void Hk_NavTick(uint8_t* s, float dt)
{
    if (!g_navQ.empty() && GetCurrentThreadId() == g_mainTid) {
        if (s != g_navSys || *(void**)(s + 0x2B8) != g_navTree) { Log("navigation: the map was replaced before it was filled, %zu objects dropped", g_navQ.size() - g_navPos); NavDrop(); if (s == g_navSys) s[0x3BA] &= ~0x10; }
        else {
            LARGE_INTEGER a; QueryPerformanceCounter(&a); double t = 0; bool all = !g_tcArmed || ++g_navFrames > 60;
            while (g_navPos < g_navQ.size() && (all || t < kNavBudgetMs)) {
                NavItem it = g_navQ[g_navPos++];
                if (it.ref[2] > 1 && (*(uint32_t*)(it.data + 0xC8) & 1)) Hk_NavDemand(s, it.data);
                NavRelease(it.ref); t = NavMs(a);
            }
            g_navWork += t; if (t > g_navWorst) g_navWorst = t;
            if (g_navPos == g_navQ.size()) {
                s[0x3BA] &= ~0x10;
                static LONG n; if (n++ < 200) Log("navigation: map filled in %d frames over %.0f ms: %zu objects, %.1f ms of work, %.1f ms at most in one frame", g_navFrames, NavMs(g_navT0), g_navQ.size(), g_navWork, g_navWorst);
                NavDrop();
            }
        }
    }
    o_NavTick(s, dt);
}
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
    bool lazy = g_navLazy && g_tcArmed && GetCurrentThreadId() == g_mainTid && !(s[0x3BA] & 0x10 && g_navQ.empty());
    if (lazy) { NavDrop(); s[0x3BA] &= ~0x10; g_navSys = s; g_navFill = true; }
    bool r = o_NavPopulate(s);
    if (lazy) {
        g_navFill = false; g_navTree = *(void**)(s + 0x2B8); g_navFrames = 0; g_navWork = g_navWorst = 0; QueryPerformanceCounter(&g_navT0);
        if (!g_navQ.empty()) s[0x3BA] |= 0x10;             // bAsyncBuildPaused, which this game never sets itself
    }
    QueryPerformanceCounter(&b);
    lSys = s; lTree = r ? *(void**)(s + 0x2B8) : nullptr; lFrame = frame; lNavs = navs; lNav = nav0;
    if (g_navLog && n++ < 200)
        Log("navigation: octree built again in %.1f ms (%zu objects left for the next frames; %s before, now %s; %d navmeshes registered, %d updates were waiting, needed: %s)",
            double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart), g_navQ.size() - g_navPos, tree ? "one was there" : "none", *(void**)(s + 0x2B8) ? "there" : "none", navs, pend, r ? "yes" : "no");
    return r;
}
static void InstallNavProbe()
{
    g_navSkip = IniInt(L"Motor", L"MapaInimigosSemRepetir", 0) != 0; g_navLog = IniInt(L"Profiler", L"MedirNavegacao", 0) != 0;
    g_navLazy = IniInt(L"Motor", L"MapaInimigosAosPoucos", 0) != 0;
    if (!g_navSkip && !g_navLog && !g_navLazy) return;
    static const uint8_t sig[] = { 0x48, 0x8B, 0xC4, 0x53, 0x41, 0x54, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x89, 0x68, 0x08, 0x33, 0xDB };
    uint8_t* p = g_base + 0x6288690;
    if (memcmp(p, sig, sizeof sig)) { Log("navigation: code differs from the analysed build, nothing changed"); return; }
    if (MH_CreateHook(p, (void*)Hk_NavPopulate, (void**)&o_NavPopulate) == MH_OK && MH_EnableHook(p) == MH_OK) Log("navigation: octree %s", g_navSkip ? "is not built twice in the same frame" : "rebuilds are measured");
    if (!g_navLazy) return;
    static const uint8_t sTick[] = { 0x40, 0x55, 0x53, 0x48, 0x8D, 0x6C, 0x24, 0xB1, 0x48, 0x81, 0xEC, 0xF8 }, sAdd[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x68, 0x10, 0x48 }, sDem[] = { 0x48, 0x83, 0xEC, 0x38, 0x48, 0x8D, 0x81, 0x68, 0x02, 0x00, 0x00, 0x48 };
    uint8_t *t = g_base + 0x62A5F30, *ad = g_base + 0x6284B00, *de = g_base + 0x628AC00;
    if (!o_NavPopulate || memcmp(t, sTick, sizeof sTick) || memcmp(ad, sAdd, sizeof sAdd) || memcmp(de, sDem, sizeof sDem)) { g_navLazy = false; Log("navigation: code differs, the map is built in one frame as before"); return; }
    bool ok = MH_CreateHook(t, (void*)Hk_NavTick, (void**)&o_NavTick) == MH_OK && MH_CreateHook(ad, (void*)Hk_NavAddNode, (void**)&o_NavAddNode) == MH_OK && MH_CreateHook(de, (void*)Hk_NavDemand, (void**)&o_NavDemand) == MH_OK
        && MH_EnableHook(t) == MH_OK && MH_EnableHook(de) == MH_OK && MH_EnableHook(ad) == MH_OK;
    g_navLazy = ok; Log("navigation: enemy map of a new area %s", ok ? "is filled over several frames" : "could not be split");
}
