// ---------------------------------------------------------------- [Carregamento] AreasMaisCedo (1.23.0)
// Objects that come into view while the player walks into an area. The game loads and shows a piece of the map when the camera
// touches the volume drawn around it (UWorld::ProcessLevelStreamingVolumes 0x5D00620 -> AVolume::EncompassesPoint 0x605BE70, with
// a radius of 0). Here that one question is asked with a radius of some metres: the same pieces come in a little before the border
// and stay a little after it. Nothing is ever taken out of the world sooner. Volumes that make the game wait for the load, or that
// load without showing, keep their size. Pieces that the game itself takes out (AZingangLevelStreamingVolume 0x43CE8B0, its
// UnloadStreamingLevelNames) are not brought back by the radius, only by really entering their volume again.
// 1.24.2: a piece asked for early is only LOADED; it goes into the world when the camera really enters its volume, as in the game.
// Until 1.24.1 it went in up to 7 s early (or without ever being entered), and what starts with a piece, such as the music of
// its area, could start in the wrong place. The volume is answered as "inside" with the engine's own usage 4 (load, not visible),
// put back after ProcessLevelStreamingVolumes. After leaving it stays visible for 2 s, so that walking along a border does not flicker.
struct EaVol { uint8_t* vol; double asked, seen, ready, inAt, closeAt; bool in; std::vector<uint8_t*> levels; };
struct EaState {                                           // no game calls in here, tested on its own
    std::vector<EaVol> vols; std::vector<uint8_t*> out;    // out = levels the game has taken out by itself
    EaVol* Find(uint8_t* v) { for (auto& e : vols) if (e.vol == v) return &e; return nullptr; }
    bool Blocked(const EaVol& e) const { for (uint8_t* l : e.levels) if (std::find(out.begin(), out.end(), l) != out.end()) return true; return false; }
    void Entered(const std::vector<uint8_t*>& levels) { for (uint8_t* l : levels) out.erase(std::remove(out.begin(), out.end(), l), out.end()); }
    void TakenOut(uint8_t* l) { if (l && std::find(out.begin(), out.end(), l) == out.end()) out.push_back(l); }
    void Forget(double now) { for (size_t i = 0; i < vols.size();) if (now - vols[i].seen > 3.0) vols.erase(vols.begin() + i); else ++i; }
};
static EaState g_ea; static float g_eaRadius; static LONG g_eaCalls;                    // game thread only
static struct { int entered, ready, asked, held; double lead, least; double last; } g_eaRep;

typedef bool (*Encompasses_t)(uint8_t* vol, const float* at, float radius, float* dist); static Encompasses_t o_Encompasses;
static void EaLevels(uint8_t* vol, uint32_t list, std::vector<uint8_t*>& out)           // TArray<FName> of a volume -> ULevelStreaming*
{
    uint64_t* names = *(uint64_t**)(vol + list); int n = *(int*)(vol + list + 8); if (!names || n <= 0 || n > 256) return;
    for (int i = 0; i < n; ++i) if (uint8_t* l = ((uint8_t* (*)(void*, uint64_t))(g_base + 0x5C3D750))(vol, names[i])) out.push_back(l);
}
static bool EaLoaded(const EaVol& e) { for (uint8_t* l : e.levels) if (!*(void**)(l + 0x128)) return false; return true; }   // ULevelStreaming::LoadedLevel
static std::vector<uint8_t*> g_eaUsage;                                                 // volumes whose usage is 4 for the moment
typedef void (*ProcessVolumes_t)(void* world, const float* at); static ProcessVolumes_t o_ProcessVolumes;
static void Hk_ProcessVolumes(void* world, const float* at)
{
    o_ProcessVolumes(world, at);
    if (GetCurrentThreadId() == g_mainTid) { for (uint8_t* v : g_eaUsage) v[0x26C] = 1; g_eaUsage.clear(); }
}
static bool EaAsk(uint8_t* vol, const float* at)
{
    float d = -1; double now = NowSec(); ++g_eaCalls;
    if (!o_Encompasses(vol, at, g_eaRadius, &d)) return false;
    EaVol* e = g_ea.Find(vol);
    if (d <= 0) {                                          // really inside, as the game asks it
        if (!g_ea.out.empty()) { std::vector<uint8_t*> l; if (e) l = e->levels; else EaLevels(vol, 0x258, l); g_ea.Entered(l); }
        if (e) {
            e->seen = e->inAt = now;
            if (!e->in) {
                e->in = true; double lead = now - e->asked; bool ready = e->ready > 0 || EaLoaded(*e);
                g_eaRep.least = g_eaRep.entered ? std::min(g_eaRep.least, lead) : lead; ++g_eaRep.entered; g_eaRep.ready += ready; g_eaRep.lead += lead; g_eaRep.last = now;
            }
        }
        return true;
    }
    if (!e) {
        if (g_ea.vols.size() >= 256) return false;
        EaVol n = {}; n.vol = vol; n.asked = now; EaLevels(vol, 0x258, n.levels); g_ea.vols.push_back(n); e = &g_ea.vols.back(); ++g_eaRep.asked;
    }
    e->seen = now;
    if (!g_ea.out.empty() && g_ea.Blocked(*e)) { ++g_eaRep.held; e->asked = now; return false; }
    if (!e->ready && EaLoaded(*e)) e->ready = now;
    if (e->in && now - e->inAt < 2.0) return true;         // just left
    if (e->in) { e->in = false; e->asked = now; }
    if (d > 500) e->closeAt = 0;
    else if (g_reserveFirst && d < 250) { if (!e->closeAt) e->closeAt = now; if (now - e->closeAt < 0.7) g_worldFillUntil = now + 0.2; }   // at the border: fill the frame reserve, once
    g_eaUsage.push_back(vol); vol[0x26C] = 4;              // loaded, not visible
    return true;
}
static bool Hk_Encompasses(uint8_t* vol, const float* at, float radius, float* dist)
{
    if (__builtin_return_address(0) != g_base + 0x5D00AA0 || !g_tcArmed || radius != 0 || dist || vol[0x26C] != 1 || GetCurrentThreadId() != g_mainTid) return o_Encompasses(vol, at, radius, dist);
    return EaAsk(vol, at);
}
typedef void (*VolumeCheck_t)(uint8_t* vol, const float* at, bool unload); static VolumeCheck_t o_VolumeCheck;
static void Hk_VolumeCheck(uint8_t* vol, const float* at, bool unload)
{
    if (GetCurrentThreadId() == g_mainTid && *(int*)(vol + 0x280) > 0 && o_Encompasses(vol, at, 0, nullptr)) {   // the levels it takes out now
        std::vector<uint8_t*> l; EaLevels(vol, 0x278, l); for (uint8_t* p : l) g_ea.TakenOut(p);
    }
    o_VolumeCheck(vol, at, unload);
}
static void EarlyReset() { g_ea.vols.clear(); g_ea.out.clear(); }                       // another map
static void EarlyReport()                                                               // game thread, once per frame
{
    if (g_eaRadius <= 0 || !g_tcArmed) return;
    static int logs, frames; static bool said; double now = NowSec();
    g_ea.Forget(now);
    if (!said && ++frames == 6000) { said = true; if (!g_eaCalls) Log("areas: this map does not use the volumes of the engine, nothing is asked for earlier"); }
    if (!g_eaRep.entered || now - g_eaRep.last < 1.0) return;
    if (logs++ < 200) Log("areas: %d volumes entered, asked for %.1f s before on average (%.1f s at least), %d of them were loaded on entering; %d volumes came near, %d refusals (taken out by the game)",
        g_eaRep.entered, g_eaRep.lead / g_eaRep.entered, g_eaRep.least, g_eaRep.ready, g_eaRep.asked, g_eaRep.held);
    g_eaRep = {};
}
static void InstallEarlyArea()
{
    int m = IniInt(L"Carregamento", L"AreasMaisCedo", 0); if (m <= 0) return;
    static const uint8_t s1[] = { 0x40,0x53,0x48,0x83,0xEC,0x40,0x48,0x8B,0x89,0x38,0x02,0x00,0x00,0x49,0x8B,0xD9 };
    static const uint8_t s2[] = { 0x45,0x33,0xC9,0x0F,0x57,0xD2,0xF2,0x0F,0x11,0x45,0xC0,0x48,0x8B,0xCB,0x89,0x45,0xC8,0xE8,0xD0,0xB3,0x35,0x00 };
    static const uint8_t s3[] = { 0x40,0x53,0x56,0x48,0x83,0xEC,0x68,0x48,0x8B,0xF1,0xB3,0x01,0x45,0x84,0xC0,0x74,0x0A,0x83,0xB9,0x80 };
    static const uint8_t s4[] = { 0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x74,0x24,0x20,0x48,0x89,0x54,0x24,0x10,0x55 };
    static const uint8_t s5[] = { 0x48,0x8B,0x81,0x28,0x01,0x00,0x00,0x48,0x85,0xC0,0x74,0x0C,0xF6,0x80,0xF4,0x01 };
    uint8_t *p1 = g_base + 0x605BE70, *p3 = g_base + 0x43CE8B0, *p4 = g_base + 0x5D00620;
    static const uint8_t s6[] = { 0x40,0x55,0x53,0x56,0x57,0x41,0x57,0x48,0x8D,0xAC,0x24 };
    static const uint8_t s7[] = { 0x45,0x32,0xFF,0x40,0xB6,0x01,0x45,0x32,0xF6 };        // usage 4: not visible, visibility changes, no blocking
    if (memcmp(p1, s1, sizeof s1) || memcmp(g_base + 0x5D00A8A, s2, sizeof s2) || memcmp(p3, s3, sizeof s3) || memcmp(g_base + 0x5C3D750, s4, sizeof s4) || memcmp(g_base + 0x5CFE320, s5, sizeof s5) || memcmp(p4, s6, sizeof s6) || memcmp(g_base + 0x5D00B22, s7, sizeof s7))
    { Log("areas: code differs from the analysed build, nothing changed"); return; }
    if (MH_CreateHook(p1, (void*)Hk_Encompasses, (void**)&o_Encompasses) != MH_OK || MH_CreateHook(p3, (void*)Hk_VolumeCheck, (void**)&o_VolumeCheck) != MH_OK
        || MH_CreateHook(p4, (void*)Hk_ProcessVolumes, (void**)&o_ProcessVolumes) != MH_OK || MH_EnableHook(p4) != MH_OK
        || MH_EnableHook(p1) != MH_OK || MH_EnableHook(p3) != MH_OK) { MH_DisableHook(p1); MH_DisableHook(p3); MH_DisableHook(p4); Log("areas: hook failed, nothing changed"); return; }
    g_eaRadius = (float)std::min(m, 50) * 100;
    Log("areas: the pieces of the map are loaded %d m before their border and go in when it is crossed", std::min(m, 50));
}
