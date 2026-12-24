// ---------------------------------------------------------------- [Render] LuzAntecipada (1.22.0)
// The baked light of this game lives in virtual textures. When a piece of the map comes into the world, the lowest tile of each of
// its light textures must be in video memory in that same frame, so the render thread waits for the disk and the decoder
// (FVirtualTextureSystem::Update 0x4FC5D10 -> SubmitRequests 0x4FC3630 -> AcquireTaskResult 0x6054C40). With 16 pieces at once that
// was the strongest fall of the 1.21.9 test: 12 late frames in a row, up to 28 ms (138.4 s), and the same in 1.19.0 (203.7 s).
// Here those tiles are asked for as soon as the piece wants to come in, through the engine's own request, and the piece waits up to
// 0.15 s for them, outside the world, while the game keeps its pace. The image is the same: same tiles, only asked for earlier.
struct LaTile { uint32_t handle, addr; uint8_t level, mask, st; LONG frame; };          // st: 0 to ask, 2 on its way, 3 there, 4 nothing to do
struct LaLevel { uint8_t* level; double first, seen, readyAt; int calls; bool ready, gone, held, counted; std::vector<uint32_t> handles; std::vector<LaTile> tiles; bool expanded; };
static SRWLOCK g_laLock = SRWLOCK_INIT; static std::vector<LaLevel> g_la; static int g_laOn;
static uint32_t g_laMine[1024]; static volatile LONG g_laMineN;                         // producers asked for in advance, for the report
static const uint32_t kLaLimit = 0x83A3954;                                             // r.VT.NumTranscodeRequests

// The tiles the engine will lock for a texture of its own (the same sums as FAllocatedVirtualTexture, 0x4F75560 and 0x4F911A0)
static uint32_t LaCeilLog2(uint32_t v) { uint32_t r = 0; while (r < 31 && (1u << r) < v) ++r; return r; }
static uint32_t LaMorton(uint32_t x, uint32_t y)
{
    auto spread = [](uint32_t v) { v &= 0xFFFF; v = (v ^ (v << 8)) & 0xFF00FF; v = (v ^ (v << 4)) & 0xF0F0F0F; v = (v ^ (v << 2)) & 0x33333333; return (v ^ (v << 1)) & 0x55555555; };
    return (spread(x) | (spread(y) << 1)) & 0xFFFFFF;
}
static void LaTilesOf(uint32_t handle, uint32_t tilesW, uint32_t tilesH, uint32_t blocksW, uint32_t blocksH, uint8_t maxLevel, uint8_t layers, std::vector<LaTile>& out)
{
    uint32_t w = tilesW * blocksW, h = tilesH * blocksH; if (!w || !h || !layers || layers > 8) return;
    uint32_t lv = std::min({ (uint32_t)maxLevel, LaCeilLog2(std::max(w, h)), 12u }), s = 1u << lv;
    uint32_t nx = (w + s - 1) / s, ny = (h + s - 1) / s; if (nx * ny > 64) return;
    for (uint32_t y = 0; y < ny; ++y) for (uint32_t x = 0; x < nx; ++x) out.push_back({ handle, LaMorton(x, y), (uint8_t)lv, (uint8_t)((1u << layers) - 1), 0, 0 });
}
static uint8_t* LaProducer(uint8_t* sys, uint32_t handle)                               // FVirtualTextureProducerCollection::FindProducer
{
    uint32_t i = handle & 0x3FFFFF; if (i >= *(uint32_t*)(sys + 0xA0)) return nullptr;
    uint8_t* e = *(uint8_t**)(sys + 0x98) + (size_t)i * 0x60;
    return *(uint16_t*)(e + 0x5C) == (uint16_t)(handle >> 22) && e[8] && *(void**)(e + 0x48) ? e : nullptr;
}

// Render thread, once per update of the virtual textures
typedef void (*VtUpdate_t)(uint8_t* sys, void* cmd, uint32_t feature, void* scene); static VtUpdate_t o_VtUpdate;
typedef void* (*VtRequest_t)(void* vt, void* result, const uint32_t* handle, uint8_t layers, uint8_t level, uint64_t addr, uint32_t priority);
static int g_laWaits, g_laWaitsMine; static double g_laWaitMs, g_laWaitMost, g_laWaitLast;
static void LaRequests(uint8_t* sys)
{
    static LONG frame; static int base; static bool raised; ++frame;
    int* limit = (int*)(g_base + kLaLimit);
    AcquireSRWLockExclusive(&g_laLock);
    int mine = 0; for (auto& l : g_la) if (!l.gone) for (auto& t : l.tiles) mine += t.st == 2 || t.st == 3;
    bool any = false; for (auto& l : g_la) any = any || (!l.gone && (!l.expanded || !l.tiles.empty()));
    if (any && !raised) { base = *limit; raised = true; }
    if (raised) *limit = any ? base + mine + 64 : base;    // the tiles kept here must not take the place of the engine's own requests
    if (!any) raised = false;
    if (any) for (auto& l : g_la) {
        if (l.gone) continue;
        if (!l.expanded) {
            l.expanded = true;
            for (uint32_t h : l.handles) if (uint8_t* e = LaProducer(sys, h)) {
                LaTilesOf(h, *(uint32_t*)(e + 0x14), *(uint32_t*)(e + 0x18), *(uint16_t*)(e + 0x20), *(uint16_t*)(e + 0x22), e[0x25], e[0x26], l.tiles);
                g_laMine[InterlockedIncrement(&g_laMineN) & 1023] = h;
            }
        }
        bool all = true;
        for (auto& t : l.tiles) {
            if (t.st == 4 || (t.st == 3 && frame - t.frame < 40)) continue;             // an unused tile is dropped by the engine after 60 updates: asked again
            uint8_t* e = LaProducer(sys, t.handle); if (!e) { t.st = 4; continue; }
            void* vt = *(void**)(e + 0x48); struct { uint64_t h; int st; int pad; } r = {};
            ((VtRequest_t)(*(void***)vt)[2])(vt, &r, &t.handle, t.mask, t.level, t.addr, 1);
            uint8_t was = t.st; t.st = r.st == 3 ? 3 : r.st == 2 ? 2 : r.st == 1 ? 0 : 4;
            if (t.st == 2 && was != 2) t.frame = frame;
            all = all && t.st >= 3;
        }
        if (all && !l.ready) { l.ready = true; l.readyAt = NowSec(); }
    }
    if (raised) { mine = 0; for (auto& l : g_la) if (!l.gone) for (auto& t : l.tiles) mine += t.st == 2 || t.st == 3; *limit = base + mine; }
    ReleaseSRWLockExclusive(&g_laLock);
    if (g_laWaits && NowSec() - g_laWaitLast > 1.0) {
        static int logs; if (logs++ < 200) Log("light: the render thread waited for %d texture tiles, %.1f ms in all, %.1f ms at most in one (%d of them had been asked for in advance)", g_laWaits, g_laWaitMs, g_laWaitMost, g_laWaitsMine);
        g_laWaits = g_laWaitsMine = 0; g_laWaitMs = g_laWaitMost = 0;
    }
}
static void Hk_VtUpdate(uint8_t* sys, void* cmd, uint32_t feature, void* scene)
{
    if (g_laOn && sys) LaRequests(sys);
    o_VtUpdate(sys, cmd, feature, scene);
}
typedef void* (*VtAcquire_t)(uint8_t* cache, uint32_t index); static VtAcquire_t o_VtAcquire;
static void* Hk_VtAcquire(uint8_t* cache, uint32_t index)                               // render thread; waits if the tile is not decoded yet
{
    uint8_t* e = *(uint8_t**)cache + (size_t)index * 64; uint8_t* ev = *(uint8_t**)(e + 8);
    if (!g_tcArmed || !ev || (*(volatile uint64_t*)(ev + 8) >> 26 & 1)) return o_VtAcquire(cache, index);
    uint32_t h = *(uint32_t*)e; bool mine = false; for (uint32_t m : g_laMine) mine = mine || m == h;
    double a = NowSec(); void* r = o_VtAcquire(cache, index); double b = NowSec(), ms = (b - a) * 1000;
    ++g_laWaits; g_laWaitsMine += mine; g_laWaitMs += ms; g_laWaitMost = std::max(g_laWaitMost, ms); g_laWaitLast = b;
    return r;
}

// Game thread. The light textures of a level that is about to come in: false = some are not created yet
static bool LaGather(uint8_t* world, uint8_t* level, std::vector<uint32_t>& out)
{
    uint8_t* reg = *(uint8_t**)(level + 0x1E0);                                         // ULevel::MapBuildData, or the one of the active lighting scenario
    if (uint8_t* sc = ((uint8_t* (*)(uint8_t*))(g_base + 0x5D11C20))(world)) if (*(uint8_t**)(sc + 0x1E0)) reg = *(uint8_t**)(sc + 0x1E0);
    if (!reg) return true;
    uint8_t* c = *(uint8_t**)(reg + 0x218); int n = *(int*)(reg + 0x220); bool all = true;
    if (!c || n <= 0 || n > 4096) return true;
    for (int i = 0; i < n; ++i, c += 0x50) {                                            // FLightmapResourceCluster
        uint8_t* tex = *(uint8_t**)(c + 0x30); if (!tex || *(void**)(c + 0x40)) continue;   // no virtual light texture, or in use already
        uint8_t* res = *(uint8_t**)(tex + 0x98); uint32_t h = res ? *(uint32_t*)(res + 0x68) : 0;
        if (h) out.push_back(h); else all = false;
    }
    return all;
}
static int g_laLevels, g_laTiles, g_laLate; static double g_laMost, g_laEnd;
// true = not yet, the level tries again in the next frame
static bool LightHold(uint8_t* world, uint8_t* level, bool limited)
{
    if (!g_laOn || (level[0x1F4] & 0x60)) return false;                                 // visible, or already on its way in
    double now = NowSec(); bool hold = false;
    AcquireSRWLockExclusive(&g_laLock);
    LaLevel* l = nullptr; for (auto& e : g_la) if (e.level == level && !e.gone) l = &e;
    if (!l && g_la.size() < 128) {
        LaLevel e = {}; e.level = level; e.first = now;
        std::vector<uint32_t> h; if (LaGather(world, level, h)) { e.handles = h; e.ready = e.expanded = h.empty(); } else e.expanded = true;
        e.calls = 0; g_la.push_back(e); l = &g_la.back(); l->held = !l->ready;
    }
    else if (l && !l->ready && l->handles.empty()) {                                    // a texture was not created yet: look again
        std::vector<uint32_t> h; if (LaGather(world, level, h)) { l->handles = h; l->expanded = h.empty(); l->ready = h.empty(); }
    }
    if (l) {
        l->seen = now; ++l->calls;
        hold = limited && !l->ready && now - l->first < 0.15 && l->calls < 60;
        if (!hold && l->held && !l->counted && *(uint8_t**)(world + 0xD0) == nullptr) {
            l->counted = true; ++g_laLevels; g_laTiles += (int)l->tiles.size(); if (!l->ready) ++g_laLate; else g_laMost = std::max(g_laMost, (l->readyAt - l->first) * 1000); g_laEnd = now;
        }
    }
    ReleaseSRWLockExclusive(&g_laLock);
    return hold;
}
static void LightEntered(uint8_t* level)                                                // it is in the world: the engine takes over its tiles
{
    if (!g_laOn) return;
    AcquireSRWLockExclusive(&g_laLock); for (auto& e : g_la) if (e.level == level) e.gone = true; ReleaseSRWLockExclusive(&g_laLock);
}
static void LightReport()                                                               // game thread, once per frame
{
    static int logs; double now = NowSec();
    if (g_laOn && TryAcquireSRWLockExclusive(&g_laLock)) {                              // levels that were given up or are long in the world
        for (size_t i = 0; i < g_la.size();) if (now - g_la[i].seen > 2.0) g_la.erase(g_la.begin() + i); else ++i;
        ReleaseSRWLockExclusive(&g_laLock);
    }
    if (!g_laLevels || now - g_laEnd < 1.0) return;
    if (logs++ < 200) Log("light: %d levels had their %d light tiles asked for in advance, there after %.0f ms at most, %d levels went in without them", g_laLevels, g_laTiles, g_laMost, g_laLate);
    g_laLevels = g_laTiles = g_laLate = 0; g_laMost = 0;
}
static void InstallLightAhead()                                                         // the AddToWorld hook (meshgate.inc) must be there
{
    if (IniInt(L"Render", L"LuzAntecipada", 0) == 0) return;
    static const uint8_t s1[] = { 0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8D,0xAC,0x24,0x48,0xFD,0xFF };
    static const uint8_t s2[] = { 0x40,0x53,0x55,0x56,0x48,0x83,0xEC,0x30,0x48,0x8B,0x29,0x48,0x8B,0xDA,0x4C,0x89,0x64,0x24,0x60,0x48 };
    static const uint8_t s3[] = { 0x48,0x63,0x81,0x40,0x01,0x00,0x00,0x85,0xC0,0x7E,0x32 }, s4[] = { 0x4C,0x8B,0xDC,0x55,0x41,0x55,0x49,0x8D,0x6B,0xA1 };
    static const uint8_t s5[] = { 0x40,0x53,0x48,0x83,0xEC,0x40,0x44,0x0F,0xB6,0x51,0x50 };
    uint8_t *p1 = g_base + 0x4FC5D10, *p2 = g_base + 0x6054C40;
    if (memcmp(p1, s1, sizeof s1) || memcmp(p2, s2, sizeof s2) || memcmp(g_base + 0x5D11C20, s3, sizeof s3) || memcmp(g_base + 0x5CF3930, s4, sizeof s4) || memcmp(g_base + 0x606B4D0, s5, sizeof s5))
    { Log("light: code differs from the analysed build, nothing changed"); return; }
    if (MH_CreateHook(p1, (void*)Hk_VtUpdate, (void**)&o_VtUpdate) != MH_OK || MH_CreateHook(p2, (void*)Hk_VtAcquire, (void**)&o_VtAcquire) != MH_OK
        || MH_EnableHook(p1) != MH_OK || MH_EnableHook(p2) != MH_OK) { MH_DisableHook(p1); MH_DisableHook(p2); Log("light: hook failed, nothing changed"); return; }
    g_laOn = 1;
    Log("light: the light textures of a new area are asked for before it comes in");
}
