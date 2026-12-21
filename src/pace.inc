#include <algorithm>
// ---------------------------------------------------------------- [Ritmo] precise frame pacing (1.15.0)
// Precise limiter: high-resolution waitable timer + short spin at the end, 0.5 ms Windows timer, precise Sleep.
// The game thread waits at the start of each frame until the next slot of a fixed grid. A frame that runs
// late does not make the next ones rush to catch up (no burst after a hitch): the grid restarts from now.
// Nothing in the image changes.
static int g_paceFps;                 // [Ritmo] FpsFixo (0 = off)
static int g_paceSpinUs = 1000;       // [Ritmo] SpinUs: last part of each wait done by spinning (precision)
static HANDLE g_paceTimer;            // high-resolution waitable timer, game thread only
static bool g_paceHighRes;
static LONGLONG g_paceNext;           // start of the next frame on the grid (0 = restart the grid)
static LONG g_paceFrames, g_paceLate; // last minute: frames paced, frames that came late
static double g_paceWaitMs, g_paceNextLog, g_paceErrSumUs, g_paceErrMaxUs; static LONG g_paceErrN, g_paceErrOver100;
static int g_preciseSleep;
static bool g_paceAuto, g_paceNeedHz = true;   // FpsFixo=auto: PorcentoHz % of the refresh rate of the game's monitor
static int g_paceHzPct = 95, g_paceHz, g_paceLimHz, g_paceMaxFps = 200;
// [Ritmo] Adaptativo: the limit follows what the PC can hold steady in the current area (90% of the recent
// frames need at most X ms of work -> limit = 1000 / (X + Folga%)), never above FpsFixo. It drops at once
// when an area gets heavier and only goes back up after 3 s of room, in 5 fps steps, so the line stays flat.
static int g_paceAdapt = 1, g_paceHeadPct = 12, g_paceMin = 60, g_paceCur;
static float g_paceWork[240]; static int g_paceWi, g_paceWn, g_paceSinceEval; static double g_paceUpSince;
static LONG g_paceChanges, g_paceMild;

static double PaceWorkPct(double pct)
{
    float tmp[240]; int n = g_paceWn; memcpy(tmp, g_paceWork, sizeof(float) * n);
    int k = (int)(n * pct); if (k >= n) k = n - 1;
    std::nth_element(tmp, tmp + k, tmp + n);
    return tmp[k];
}

static int GameMonitorHz()
{
    HWND w = GetForegroundWindow(); DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    HMONITOR m = (w && pid == GetCurrentProcessId()) ? MonitorFromWindow(w, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi = {}; mi.cbSize = sizeof mi;
    DEVMODEW dm = {}; dm.dmSize = sizeof dm;
    if (m && GetMonitorInfoW(m, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) return (int)dm.dmDisplayFrequency;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) return (int)dm.dmDisplayFrequency;
    return 0;
}
static volatile LONG64 g_sleepCalls;

static HANDLE PaceMakeTimer(bool* highRes)
{
    // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (Windows 10 1803+): wakes within ~0.1 ms instead of the 0.5-1 ms timer tick
    HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002, TIMER_ALL_ACCESS);
    if (highRes) *highRes = h != nullptr;
    if (!h) h = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    return h;
}

static void PreciseWaitUntil(LONGLONG until)
{
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    LONGLONG spin = (LONGLONG)g_paceSpinUs * g_qpf.QuadPart / 1000000;
    LONGLONG remain = until - t.QuadPart;
    if (remain > spin) {
        LONGLONG us = (remain - spin) * 1000000 / g_qpf.QuadPart;
        bool waited = false;
        if (g_paceTimer) {
            LARGE_INTEGER due; due.QuadPart = -us * 10;
            if (SetWaitableTimerEx(g_paceTimer, &due, 0, nullptr, nullptr, nullptr, 0)) { WaitForSingleObject(g_paceTimer, 100); waited = true; }
        }
        if (!waited && us >= 2000) Sleep((DWORD)(us / 1000 - 1));
    }
    do { YieldProcessor(); QueryPerformanceCounter(&t); } while (t.QuadPart < until);
}

// game thread, start of every frame, only in gameplay (not in menus / loading)
static void PaceFixed(LONGLONG lastTick)
{
    if (g_paceAuto && g_paceNeedHz) {   // once per gameplay map, behind the loading screen
        g_paceNeedHz = false; g_paceWn = g_paceWi = 0; g_paceCur = 0;
        int hz = GameMonitorHz();
        if (hz != g_paceHz) {
            g_paceHz = hz;
            g_paceFps = hz >= 50 ? hz * g_paceHzPct / 100 : 0;
            // 1.15.17: [Ritmo] LimiteHz = 144 / 165 / ... : the same % under that value (144 -> 136, 165 -> 156),
            // never above the % of the monitor's own refresh rate
            if (g_paceLimHz >= 30) { int lim = g_paceLimHz * g_paceHzPct / 100; if (g_paceFps <= 0 || lim < g_paceFps) g_paceFps = lim; }
            // 1.15.18: the game itself does not go above 200 fps -> free mode tops out at FpsMaximo (200)
            if (g_paceMaxFps > 0 && (g_paceFps <= 0 || g_paceFps > g_paceMaxFps)) g_paceFps = g_paceMaxFps;
            if (g_paceFps > 0) Log("pace: monitor at %d Hz%s -> limit %d fps (%d%%, inside the VRR range), free below that", hz, g_paceLimHz >= 30 ? " (LimiteHz set)" : (g_paceMaxFps > 0 && g_paceFps == g_paceMaxFps ? " (game maximum)" : ""), g_paceFps, g_paceHzPct);
            else Log("pace: monitor refresh rate unknown (%d), no limit", hz);
        }
    }
    if (g_paceFps <= 0 || !lastTick) return;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    double nowS = double(t.QuadPart - g_qpc0.QuadPart) / double(g_qpf.QuadPart);
    if (nowS >= g_paceNextLog) {
        if (g_paceNextLog > 0 && g_paceFrames)
            Log("pace: last minute %ld frames, limit now %d fps (ceiling %d, %ld changes), %ld came late (no catch-up), %.2f ms average wait; limiter precision: %.1f us average, %.0f us worst, %ld waits off by more than 0.1 ms",
                g_paceFrames, g_paceCur, g_paceFps, g_paceChanges, g_paceLate, g_paceWaitMs / g_paceFrames, g_paceErrN ? g_paceErrSumUs / g_paceErrN : 0.0, g_paceErrMaxUs, g_paceErrOver100);
        g_paceFrames = g_paceLate = g_paceErrN = g_paceErrOver100 = g_paceChanges = 0; g_paceWaitMs = g_paceErrSumUs = g_paceErrMaxUs = 0; g_paceNextLog = nowS + 60;
    }
    if (!g_paceCur || !g_paceAdapt) g_paceCur = g_paceFps;
    LONGLONG period = (LONGLONG)(double(g_qpf.QuadPart) / g_paceCur);
    if (!g_paceNext) g_paceNext = lastTick + period;
    ++g_paceFrames;
    {   // Adaptativo: frames that overran their slot by a little (not big hitches) mean the PC can't hold this limit here
        LONGLONG over = t.QuadPart - g_paceNext;
        bool mild = over > period / 8 && over < period;
        g_paceWork[g_paceWi] = mild ? 1.f : 0.f; g_paceWi = (g_paceWi + 1) % 120; if (g_paceWn < 120) ++g_paceWn;
        if (mild) ++g_paceMild;
        if (g_paceAdapt && ++g_paceSinceEval >= 120 && g_paceWn >= 120) {
            int n = 0; for (int i = 0; i < 120; ++i) n += g_paceWork[i] > 0.5f;
            if (n >= 3) {   // 3 of 120 frames (2.5%) is enough to show as an uneven line
                int prev = g_paceCur, want = g_paceCur * 95 / 100; want -= want % 5;
                if (want < g_paceMin) want = g_paceMin;
                if (want < prev) {
                    g_paceCur = want; ++g_paceChanges; g_paceSinceEval = 0; g_paceWn = g_paceWi = 0;
                    if (g_paceChanges <= 30) Log("pace: %d of the last 120 frames missed %d fps -> steady limit %d fps (stays until the next map)", n, prev, want);
                    period = (LONGLONG)(double(g_qpf.QuadPart) / g_paceCur);
                }
            }
        }
    }
    if (t.QuadPart >= g_paceNext) {
        // late: go now, the next slot counts from now (no grid catch-up, no burst of short frames)
        if (t.QuadPart - g_paceNext > period / 8) ++g_paceLate;
        g_paceNext = t.QuadPart + period;
        return;
    }
    PreciseWaitUntil(g_paceNext);
    {   // how far past the slot the game thread really woke up (what RTSS / Special K call limiter precision)
        LARGE_INTEGER w; QueryPerformanceCounter(&w);
        double e = double(w.QuadPart - g_paceNext) * 1e6 / double(g_qpf.QuadPart);
        g_paceErrSumUs += e; ++g_paceErrN; if (e > g_paceErrMaxUs) g_paceErrMaxUs = e; if (e > 100) ++g_paceErrOver100;
    }
    g_paceWaitMs += double(g_paceNext - t.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    g_paceNext += period;
}

// exe's Sleep(1..49 ms): high-resolution timer instead of the 1-15 ms Windows tick (UE4's own limiter and
// waits use it). Sleep(0) and long sleeps are passed through untouched.
typedef void(WINAPI* Sleep_t)(DWORD);
static Sleep_t o_ExeSleep;
static thread_local HANDLE t_sleepTimer;
static thread_local bool t_sleepTried;
static void WINAPI Hk_ExeSleep(DWORD ms)
{
    if (ms == 0 || ms >= 50) { o_ExeSleep(ms); return; }
    if (!t_sleepTried) { t_sleepTried = true; bool hr = false; t_sleepTimer = PaceMakeTimer(&hr); if (!hr && t_sleepTimer) { CloseHandle(t_sleepTimer); t_sleepTimer = nullptr; } }
    if (t_sleepTimer) {
        LARGE_INTEGER due; due.QuadPart = -(LONGLONG)ms * 10000;
        if (SetWaitableTimerEx(t_sleepTimer, &due, 0, nullptr, nullptr, nullptr, 0)) {
            InterlockedIncrement64(&g_sleepCalls);
            WaitForSingleObject(t_sleepTimer, ms + 50);
            return;
        }
    }
    o_ExeSleep(ms);
}

typedef LONG(NTAPI* NtSetTimerResolution_t)(ULONG, BOOLEAN, PULONG);
typedef LONG(NTAPI* NtQueryTimerResolution_t)(PULONG, PULONG, PULONG);

static void InstallPace()
{
    // Windows timer at its finest step (0.5 ms on most PCs): every wait in the game wakes on time
    if (IniInt(L"Ritmo", L"Timer05ms", 1)) {
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        auto set = (NtSetTimerResolution_t)GetProcAddress(nt, "NtSetTimerResolution");
        auto qry = (NtQueryTimerResolution_t)GetProcAddress(nt, "NtQueryTimerResolution");
        ULONG mn = 0, mx = 0, cur = 0, act = 0;
        if (qry) qry(&mn, &mx, &cur);
        if (set) { set(mx && mx > 5000 ? mx : 5000, TRUE, &act); Log("pace: Windows timer %.3f ms -> %.3f ms", cur / 10000.0, act / 10000.0); }
    }
    g_preciseSleep = IniInt(L"Ritmo", L"SleepPreciso", 1);
    if (g_preciseSleep) {
        if (PatchIat("KERNEL32.dll", "Sleep", (void*)Hk_ExeSleep, (void**)&o_ExeSleep)) Log("pace: precise Sleep on (game's 1-49 ms waits use a high-resolution timer)");
        else g_preciseSleep = 0;
    }
    g_paceLimHz = IniInt(L"Ritmo", L"LimiteHz", 0);
    g_paceMaxFps = IniInt(L"Ritmo", L"FpsMaximo", 200);
    g_paceHzPct = IniInt(L"Ritmo", L"PorcentoHz", 95); if (g_paceHzPct < 50) g_paceHzPct = 50; if (g_paceHzPct > 100) g_paceHzPct = 100;
    {
        wchar_t v[32] = {}; GetPrivateProfileStringW(L"Ritmo", L"FpsFixo", L"", v, 32, g_ini);
        if (!_wcsicmp(v, L"auto")) { g_paceAuto = true; Log("pace: limit = %d%% of the monitor's refresh rate (VRR), set when gameplay starts", g_paceHzPct); }
    }
    g_paceFps = g_paceAuto ? 0 : IniInt(L"Ritmo", L"FpsFixo", -1);
    if (!g_paceAuto && g_paceFps < 0) g_paceFps = IniInt(L"TraversalCap", L"FpsFixo", 0);   // older inis kept it under [TraversalCap]
    if (g_paceFps > 0 && g_paceFps < 30) g_paceFps = 30;
    g_paceSpinUs = IniInt(L"Ritmo", L"SpinUs", 1000); if (g_paceSpinUs < 0) g_paceSpinUs = 0; if (g_paceSpinUs > 4000) g_paceSpinUs = 4000;
    g_paceTimer = PaceMakeTimer(&g_paceHighRes);
    g_paceAdapt = IniInt(L"Ritmo", L"Adaptativo", 1);
    g_paceHeadPct = IniInt(L"Ritmo", L"Folga", 12); if (g_paceHeadPct < 0) g_paceHeadPct = 0; if (g_paceHeadPct > 50) g_paceHeadPct = 50;
    g_paceMin = IniInt(L"Ritmo", L"FpsMinimo", 60); if (g_paceMin < 30) g_paceMin = 30;
    if (g_paceAdapt) Log("pace: adaptive steady limit on (starts at the ceiling, steps down 5%% when 3 of 120 frames miss it, %d fps minimum, resets each map)", g_paceMin);
    if (g_paceFps > 0)
        Log("pace: steady %d fps in gameplay, precise limiter (%s timer + %d us spin, fixed grid, no catch-up)", g_paceFps,
            g_paceHighRes ? "high-resolution" : "normal", g_paceSpinUs);
}
