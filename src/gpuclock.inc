// ---------------------------------------------------------------- [Profiler] ClockDaPlaca (1.20.8)
// Is the card at full speed when an area arrives? NVIDIA's own nvml.dll (installed with the driver) is asked for the clocks
// from a thread of low priority, once a second and right after a late frame. Only reads: no setting of the card is touched.
static HANDLE g_clkEvt; static volatile LONG g_clkLate;                          // tenths of ms of the last late frame
static void ClockLate(double ms) { if (g_clkEvt) { InterlockedExchange(&g_clkLate, (LONG)(ms * 10)); SetEvent(g_clkEvt); } }
// Geometry builds arrive in groups (0x4A840D0, one wait of the card after each group): only counted, to see whether they come one by one
typedef void (*BlasGroup_t)(void*, void*); static BlasGroup_t o_BlasGroup; static volatile LONG g_blasGroups, g_blasInGroups, g_blasSingles;
static void Hk_BlasGroup(void* ctx, void* arr)
{
    LONG n = arr ? *(int*)((uint8_t*)arr + 8) : 0;
    if (n > 0) { InterlockedIncrement(&g_blasGroups); InterlockedExchangeAdd(&g_blasInGroups, n); if (n == 1) InterlockedIncrement(&g_blasSingles); }
    o_BlasGroup(ctx, arr);
}
static DWORD WINAPI ClockThread(LPVOID)
{
    wchar_t p[MAX_PATH]; UINT n = GetSystemDirectoryW(p, MAX_PATH); if (!n || n > MAX_PATH - 12) return 0; wcscat(p, L"\\nvml.dll");
    HMODULE m = LoadLibraryW(p); if (!m) { Log("gpu clock: nvml.dll not found, not measured"); return 0; }
    typedef int (*F0)(); typedef int (*FH)(unsigned, void**); typedef int (*FC)(void*, int, unsigned*); typedef int (*FP)(void*, int*); typedef int (*FR)(void*, unsigned long long*);
    F0 init = (F0)GetProcAddress(m, "nvmlInit_v2"); FH dev = (FH)GetProcAddress(m, "nvmlDeviceGetHandleByIndex_v2");
    FC clk = (FC)GetProcAddress(m, "nvmlDeviceGetClockInfo"), top = (FC)GetProcAddress(m, "nvmlDeviceGetMaxClockInfo");
    FP st = (FP)GetProcAddress(m, "nvmlDeviceGetPerformanceState"); FR why = (FR)GetProcAddress(m, "nvmlDeviceGetCurrentClocksThrottleReasons");
    void* h = nullptr; unsigned maxG = 0, maxM = 0;
    if (!init || !dev || !clk || !st || init() || dev(0, &h)) { Log("gpu clock: not available"); return 0; }
    if (top) { top(h, 0, &maxG); top(h, 2, &maxM); }
    Log("gpu clock: reading the card's clocks (limits %u MHz core, %u MHz memory)", maxG, maxM);
    double sum = 0, next = NowSec() + 20, worst = 0, lastLate = 0; int k = 0; unsigned lo = ~0u, hi = 0, loM = ~0u; unsigned long long all = 0; int ps = -1, logs = 0;
    for (;;) {
        bool late = WaitForSingleObject(g_clkEvt, 1000) == WAIT_OBJECT_0;
        if (!g_cuActive) continue;
        double a = NowSec(); if (late && a - lastLate < 0.1) continue;
        unsigned g = 0, me = 0; int s = -1; unsigned long long w = 0;
        if (clk(h, 0, &g)) continue;
        clk(h, 2, &me); st(h, &s); if (why) why(h, &w);
        double b = NowSec(), ms = (b - a) * 1000; if (ms > worst) worst = ms;
        if (late) { lastLate = b; if (logs++ < 200) Log("gpu clock: %u MHz core, %u MHz memory, P%d, limits 0x%llX (just after a late frame of %.1f ms)", g, me, s, w, g_clkLate / 10.0); }
        ++k; sum += g; if (g < lo) lo = g; if (g > hi) hi = g; if (me < loM) loM = me; all |= w; if (s > ps) ps = s;
        if (b >= next) {
            Log("gpu clock: last 20 s %.0f MHz core on average (%u to %u), memory %u or more, slowest state P%d, limits seen 0x%llX (1 idle, 4 power, 20/40 heat); reading took %.1f ms at most", sum / k, lo, hi, loM, ps, all, worst);
            Log("gpu clock: geometry builds since the start: %ld in %ld groups, %ld of them alone in their group", g_blasInGroups, g_blasGroups, g_blasSingles);
            sum = worst = 0; k = 0; lo = loM = ~0u; hi = 0; all = 0; ps = -1; next = b + 20;
        }
    }
}
static void InstallGpuClock()
{
    if (!g_cuHooked || !IniInt(L"Profiler", L"ClockDaPlaca", 0)) return;
    uint8_t* bg = g_base + 0x4A840D0; static const uint8_t pb[] = { 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8B, 0x32, 0x4C, 0x8B, 0xE9 };
    if (memcmp(bg, pb, sizeof pb) || MH_CreateHook(bg, (void*)Hk_BlasGroup, (void**)&o_BlasGroup) != MH_OK || MH_EnableHook(bg) != MH_OK) Log("gpu clock: geometry groups not counted");
    g_clkEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE t = CreateThread(nullptr, 0, ClockThread, nullptr, 0, nullptr);
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t); }
}
