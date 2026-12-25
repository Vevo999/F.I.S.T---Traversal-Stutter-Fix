// ---------------------------------------------------------------- [Render] PecasPorQuadro (1.21.0)
// With ray tracing on, every LOD of every static mesh of a new area is built as ray tracing geometry in the frame in which the
// mesh finishes loading, ~0.13 ms of GPU each. The loader stops for the frame only when its TIME is up, and a mesh takes it
// a few microseconds, so ~200 of them finish in one frame: a GPU frame of 28-34 ms (measured) that no reserve can hide.
// Here the loader is also told that its time is up once N pieces have finished in this frame. It is the loader's own stop:
// it goes on with the next object in the next frame, as after any frame in which the time ran out.
// Nothing is held back on the GPU side: each mesh creates and builds its geometry in one go, in the engine's order and with
// the engine's barriers, and an area is only put into the world once all of its objects have finished loading.
// Loads without a time limit (blocking ones) are never touched.
// 1.21.3: a character mesh (enemies, props with bones) has far more vertex data than a static one: the worst frame of the
// 1.21.2 test had ~1800 buffers with ~185 MB in 4 frames and almost no geometry build. Two of them fill a frame's budget.
typedef int (*PostLoadDeferred_t)(uint8_t* pkg, double start, bool useLimit, float* limit); static PostLoadDeferred_t o_PostLoadDeferred;
typedef void (*MeshPostLoad_t)(uint8_t* mesh); static MeshPostLoad_t o_MeshPostLoad, o_SkelPostLoad;
static int g_mgN;                                          // pieces per frame, 0 = off
static float* g_mgLimit;                                   // limit of the running call (game thread only, like all of this)
static UINT64 g_mgFrame; static double g_mgSince; static int g_mgCount, g_mgMesh, g_mgSkel; static bool g_mgFull;
static struct { double from, last; int pieces, meshes, skel, frames, full, most; } g_mgRun;   // one area

static int MgBudget() { return g_mgRun.full <= 90 ? g_mgN : g_mgN << std::min(5, 1 + (g_mgRun.full - 91) / 30); }   // never makes a big area wait long
static void MgNewFrame(UINT64 frame, double now)
{
    if (g_mgCount) {
        ++g_mgRun.frames; g_mgRun.pieces += g_mgCount; g_mgRun.meshes += g_mgMesh; g_mgRun.skel += g_mgSkel; g_mgRun.most = std::max(g_mgRun.most, g_mgCount); g_mgRun.last = g_mgSince;
        if (g_mgFull) ++g_mgRun.full;
    }
    if (g_mgRun.frames && now - g_mgRun.last > 0.5) {
        static int logs;
        if ((g_mgRun.pieces >= 20 || g_mgRun.skel >= 4) && logs++ < 200)
            Log("geometry: %d ray tracing pieces of %d meshes and %d character meshes arrived in %d frames over %.0f ms, most in one frame %d (loader stopped early in %d frames)",
                g_mgRun.pieces, g_mgRun.meshes, g_mgRun.skel, g_mgRun.frames, (g_mgRun.last - g_mgRun.from) * 1000, g_mgRun.most, g_mgRun.full);
        g_mgRun = {};
    }
    if (!g_mgRun.frames) g_mgRun.from = now;
    g_mgFrame = frame; g_mgSince = now; g_mgCount = g_mgMesh = g_mgSkel = 0; g_mgFull = false;
}
static int Hk_PostLoadDeferred(uint8_t* pkg, double start, bool useLimit, float* limit)
{
    if (!useLimit || !limit || !g_tcArmed || GetCurrentThreadId() != g_mainTid) {
        float* outer = g_mgLimit; g_mgLimit = nullptr;     // a blocking load inside a limited one is not limited
        int r = o_PostLoadDeferred(pkg, start, useLimit, limit);
        g_mgLimit = outer; return r;
    }
    UINT64 frame = *(volatile UINT64*)(g_base + 0x8770688); double now = NowSec();
    if (frame != g_mgFrame || now - g_mgSince > 0.025) MgNewFrame(frame, now);   // the time: a loop that waits for a load inside one frame must get through
    float l = g_mgFull ? -1.0f : *limit, *outer = g_mgLimit;   // the function only reads the limit, before every object
    g_mgLimit = &l;
    int r = o_PostLoadDeferred(pkg, start, true, &l);
    g_mgLimit = outer; return r;
}
static void Hk_MeshPostLoad(uint8_t* mesh)
{
    o_MeshPostLoad(mesh);
    if (GetCurrentThreadId() != g_mainTid || !g_mgLimit) return;
    uint8_t* rd = *(uint8_t**)(mesh + 0x70);               // render data; its first member is the array of LODs
    int lods = rd ? *(int*)(rd + 8) : 0;
    if (lods <= 0 || lods > 8) return;
    g_mgCount += lods; ++g_mgMesh;
    if (g_mgCount >= MgBudget()) { g_mgFull = true; *g_mgLimit = -1.0f; }
}
static volatile LONG g_mgSkelFree;                         // finished in blocking loads or on another thread: not spread
static void Hk_SkelPostLoad(uint8_t* mesh)
{
    o_SkelPostLoad(mesh);
    if (GetCurrentThreadId() != g_mainTid || !g_mgLimit) {
        LONG n = InterlockedIncrement(&g_mgSkelFree);
        if (g_tcArmed && n % 10 == 1 && n < 400) Log("geometry: %ld character meshes finished outside the limited loader so far", n);
        return;
    }
    uint8_t* rd = *(uint8_t**)(mesh + 0x78);               // render data; its first member is the array of LODs
    if (!rd || *(int*)(rd + 8) <= 0) return;
    g_mgCount += (g_mgN + 1) / 2; ++g_mgSkel;
    if (g_mgCount >= MgBudget()) { g_mgFull = true; *g_mgLimit = -1.0f; }
}
// 1.21.8: how long the objects of a level take to come into the world (UWorld::AddToWorld registers them a few per frame, within
// s.LevelStreamingActorsUpdateTimeLimit, and each one can be seen as soon as it is registered). Measured only.
typedef void (*AddToWorld_t)(uint8_t* world, uint8_t* level, void* transform, bool limited); static AddToWorld_t o_AddToWorld;
// 1.24.1 [Colchao] ReservaAntesDaPeca=1: with AreasMaisCedo a level is loaded long before it goes into the world, so the reserve was
// already given back when its objects and ray tracing geometry arrived (14.9 ms on the screen). Now a level that wants in
// fills the reserve first and waits up to 80 ms for it. It was asked for about a second early, so nobody sees the wait
static int g_reserveFirst;
static bool ReserveFirst(uint8_t* level, bool limited)
{
    if (!g_reserveFirst || !g_gateOn || !g_cuActive || (level[0x1F4] & 0x20)) return false;
    static double from, last;
    double now = NowSec();
    if (now - last > 0.4) from = g_gateFull ? now - 1 : now;           // reserve already in use: no wait
    last = now; g_worldFillUntil = now + 0.5;
    return limited && !(level[0x1F4] & 0x60) && now - from < 0.08;     // not one that is visible or already on its way in
}
static bool LightHold(uint8_t* world, uint8_t* level, bool limited); static void LightEntered(uint8_t* level);   // lightahead.inc
static void Hk_AddToWorld(uint8_t* world, uint8_t* level, void* transform, bool limited)
{
    static uint8_t* cur; static double from, work, most, endOf; static int frames, levels; static double allFrom, slowest; static int logs;
    if (!g_tcArmed || !level || GetCurrentThreadId() != g_mainTid) { o_AddToWorld(world, level, transform, limited); return; }
    bool light = LightHold(world, level, limited);         // 1.22.0: its light textures are still on their way
    if (ReserveFirst(level, limited) || light) return;     // 1.24.1: the reserve is filled before the level goes in
    bool mine = *(uint8_t**)(world + 0xD0) == nullptr || *(uint8_t**)(world + 0xD0) == level;   // CurrentLevelPendingVisibility: one level at a time
    double a = NowSec();
    if (mine && level != cur) { cur = level; from = a; work = most = 0; frames = 0; }
    o_AddToWorld(world, level, transform, limited);
    if (!mine) return;
    double b = NowSec(), ms = (b - a) * 1000; work += ms; most = std::max(most, ms); ++frames;
    if (!(level[0x1F4] & 0x20)) return;                    // bIsVisible: all of it is there now
    LightEntered(level);
    if (b - endOf > 1.0) { if (levels > 1 && logs++ < 200) Log("area: %d levels put into the world in %.0f ms, the slowest took %.0f ms", levels, (endOf - allFrom) * 1000, slowest); levels = 0; allFrom = from; slowest = 0; }
    ++levels; slowest = std::max(slowest, (b - from) * 1000); endOf = b;
    if (frames >= 4 && logs++ < 200) Log("area: the objects of a level came in over %d frames, %.0f ms (%.1f ms of work, %.1f ms at most in one frame)", frames, (b - from) * 1000, work, most);
    cur = nullptr;
}
static void InstallAreaMeter()
{
    g_reserveFirst = IniInt(L"Colchao", L"ReservaAntesDaPeca", 0);
    if (g_reserveFirst) Log("area: the frame reserve is filled before a level goes into the world");
    static const uint8_t s[] = { 0x48,0x8B,0xC4,0x48,0x89,0x50,0x10,0x55,0x53,0x56,0x57,0x41,0x56,0x48,0x8D,0x68,0xA1,0x48,0x81,0xEC };
    uint8_t* p = g_base + 0x60558D0;
    if (memcmp(p, s, sizeof s) || MH_CreateHook(p, (void*)Hk_AddToWorld, (void**)&o_AddToWorld) != MH_OK || MH_EnableHook(p) != MH_OK) Log("area: code differs, the time to put a level into the world is not measured");
}
static void InstallMeshGate()
{
    InstallAreaMeter();
    g_mgN = std::min(200, IniInt(L"Render", L"PecasPorQuadro", 0));
    if (g_mgN <= 0) return;
    static const uint8_t s1[] = { 0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x44, 0x88, 0x40, 0x18, 0x48, 0x89, 0x48, 0x08, 0x55, 0x53, 0x48, 0x8D, 0x68, 0xB8, 0x48, 0x81, 0xEC };
    static const uint8_t s2[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, 0x9E, 0xFB, 0x7A, 0xFE, 0x8B, 0x93, 0x9C, 0x00, 0x00, 0x00 };
    uint8_t *p1 = g_base + 0x460D080, *p2 = g_base + 0x5FA4630;
    if (memcmp(p1, s1, sizeof s1) || memcmp(p2, s2, sizeof s2)) { Log("geometry: code differs from the analysed build, nothing changed"); return; }
    if (MH_CreateHook(p1, (void*)Hk_PostLoadDeferred, (void**)&o_PostLoadDeferred) != MH_OK || MH_CreateHook(p2, (void*)Hk_MeshPostLoad, (void**)&o_MeshPostLoad) != MH_OK
        || MH_EnableHook(p1) != MH_OK || MH_EnableHook(p2) != MH_OK) { MH_DisableHook(p1); MH_DisableHook(p2); Log("geometry: hook failed, nothing changed"); return; }
    static const uint8_t s3[] = { 0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7C,0x24,0x20,0x41,0x56,0x48,0x83,0xEC,0x30,0x48,0x8B,0xD9,0xE8,0xCE,0x34 };
    uint8_t* p3 = g_base + 0x5F40CF0;                      // USkeletalMesh::PostLoad
    if (memcmp(p3, s3, sizeof s3) || MH_CreateHook(p3, (void*)Hk_SkelPostLoad, (void**)&o_SkelPostLoad) != MH_OK || MH_EnableHook(p3) != MH_OK)
        Log("geometry: character meshes are not spread (code differs)");
    Log("geometry: the loader finishes at most ~%d ray tracing pieces or 2 character meshes per frame while playing", g_mgN);
}
