// ---------------------------------------------------------------- [TraversalCap] FPS headroom during traversal
// When a new area streams in (heavy pak reads) or a hitch happens, the frame rate is held a bit lower for a
// moment (default 65% of the normal rate) so the extra loading / GPU work fits inside each frame instead of
// landing as a hitch. The game thread just waits at the start of the frame; nothing in the image changes.
static int g_tcOn, g_tcPeak = 1;
static double g_tcFactor = 0.65, g_tcHold = 1.5, g_tcWin = 0.25, g_tcRamp = 0.5;
static LONGLONG g_tcThresh = 32ll << 20;
static volatile LONG64 g_tcBytes;
// g_tcArmed is declared in main.cpp (used by profiler.inc too)
static double g_tcWinStart, g_tcUntil, g_tcBaseMs, g_tcNextLog;
static bool g_tcActive;
static LONG g_tcTrigRead, g_tcTrigPeak, g_tcTrigPkg, g_tcFrames, g_tcPkgMax;
static int g_tcPkgs = 6;
static double g_tcFactorStart = 0.65, g_tcStartDur = 0.3, g_tcBurstAt = -100;
static int g_tcNSteps; static double g_tcStepPct[8], g_tcStepEnd[8];   // [TraversalCap] Etapas = pct:ms,...
static bool g_tcPkgHigh;
static LONG g_tcPkgNow; static int g_tcBigPkgs = 300, g_tcBigPct = 55;
// g_tcAlt (main.cpp): FAsyncLoadingThread, captured from its FlushLoading

typedef void (*TcFlush_t)(void*, int);
static TcFlush_t o_TcFlush;
static volatile LONG g_warmQueue;   // pre-warm batch: requests are only queued, one flush for the whole batch
static void Hk_TcFlush(void* alt, int id)
{
    if (!g_tcAlt && alt) g_tcAlt = (uint8_t*)alt;
    if (g_warmQueue && GetCurrentThreadId() == g_mainTid) return;
    o_TcFlush(alt, id);
}
static bool EnsureFlushHook()
{
    if (o_TcFlush) return true;
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    static const uint8_t flush[] = { 0x40, 0x55, 0x56, 0x48, 0x83, 0xEC, 0x78, 0x48, 0x63, 0xEA };
    uint8_t* fn = g_base + 0x4605FA0;   // FAsyncLoadingThread::FlushLoading
    return nt->FileHeader.TimeDateStamp == 0x63648FAE && !memcmp(fn, flush, sizeof flush) &&
        MH_CreateHook(fn, (void*)Hk_TcFlush, (void**)&o_TcFlush) == MH_OK && MH_EnableHook(fn) == MH_OK;
}

typedef BOOL(WINAPI* ReadFile_t)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static ReadFile_t o_ExeReadFile;
static BOOL WINAPI Hk_ExeReadFile(HANDLE h, LPVOID b, DWORD n, LPDWORD r, LPOVERLAPPED ov)
{
    if (g_tcArmed) InterlockedExchangeAdd64(&g_tcBytes, n);
    return o_ExeReadFile(h, b, n, r, ov);
}

static void TCapTrigger(double now, int why)   // 0 hitch, 1 disk reads, 2 packages requested
{
    if (!g_tcActive) {
        g_tcActive = true; g_tcBaseMs = g_medianMs;
        Log("tcap: %s, holding %.0f fps (normal %.0f) for %.1f s", why == 2 ? "new area requested" : why == 1 ? "area streaming in" : "hitch",
            1000.0 / (g_tcBaseMs / g_tcFactor), 1000.0 / g_tcBaseMs, g_tcHold);
    }
    if (why == 2) ++g_tcTrigPkg; else if (why == 1) ++g_tcTrigRead; else ++g_tcTrigPeak;
    g_tcUntil = now + g_tcHold;
}

// game thread, start of every frame. lastTick = start of the previous frame, ms = its length (0 if unknown)
static void TCapFrame(LONGLONG lastTick, double ms)
{
    if (!lastTick) return;
    bool cushion = CushionFrame(g_tcArmed != 0);
    if (!g_tcArmed) { g_tcActive = false; g_paceNext = 0; g_paceNeedHz = true; InterlockedExchange64(&g_tcBytes, 0); CushionMenuPace(); return; }
    if (cushion) { g_paceNext = 0; return; }   // the cushion paces the frames on the screen
    if (!g_tcOn) { PaceFixed(lastTick); return; }
    double now = NowSec();
    if (now - g_tcWinStart >= g_tcWin) {
        LONGLONG b = InterlockedExchange64(&g_tcBytes, 0);
        if (b >= g_tcThresh) TCapTrigger(now, 1);
        g_tcWinStart = now;
    }
    if (g_tcAlt && g_tcPkgs > 0) {
        LONG n = *(volatile LONG*)(g_tcAlt + 0x2B4);   // packages being loaded right now (GetNumAsyncPackages)
        if (n > g_tcPkgMax) g_tcPkgMax = n;
        g_tcPkgNow = n;
        if (n >= g_tcPkgs) { if (!g_tcPkgHigh) g_tcBurstAt = now; TCapTrigger(now, 2); }   // new burst: deeper hold at its start
        g_tcPkgHigh = n >= g_tcPkgs;
    }
    if (g_tcPeak && ms > 0 && ms >= g_medianMs * 2.5 && ms >= 14.0) TCapTrigger(now, 0);
    if (g_tcActive && now >= g_tcUntil + g_tcRamp) { g_tcActive = false; Log("tcap: back to normal"); }
    if (now >= g_tcNextLog) {
        if (g_tcNextLog > 0)
            Log("tcap: last minute %ld new-area, %ld disk, %ld hitch triggers, %ld frames held, at most %ld packages loading at once",
                g_tcTrigPkg, g_tcTrigRead, g_tcTrigPeak, g_tcFrames, g_tcPkgMax);
        g_tcTrigPkg = g_tcTrigRead = g_tcTrigPeak = g_tcFrames = g_tcPkgMax = 0; g_tcNextLog = now + 60;
    }
    if (!g_tcActive) { PaceFixed(lastTick); return; }   // [Ritmo] FpsFixo: steady pace the rest of the time
    g_paceNext = 0;   // the grid restarts when the hold ends
    double f = g_tcFactor, el = now - g_tcBurstAt;
    if (g_tcNSteps) {
        if (el < g_tcStepEnd[g_tcNSteps - 1] + g_tcHold) {   // a package burst is being diluted in steps
            f = g_tcStepPct[g_tcNSteps - 1];
            for (int i = 0; i < g_tcNSteps; ++i) if (el < g_tcStepEnd[i]) { f = g_tcStepPct[i]; break; }
        }
    } else if (el < g_tcStartDur) f = g_tcFactorStart;
    if (g_tcBigPkgs > g_tcPkgs && g_tcPkgNow > g_tcPkgs) {   // big area: deeper hold, in proportion to how much is still loading
        double k = double(g_tcPkgNow - g_tcPkgs) / double(g_tcBigPkgs - g_tcPkgs); if (k > 1) k = 1;
        double fb = 0.90 + (g_tcBigPct / 100.0 - 0.90) * k;
        if (fb < f) f = fb;
    }
    double base = g_tcBaseMs, target = base / f;
    if (now > g_tcUntil) target += (base - target) * ((now - g_tcUntil) / g_tcRamp);   // ease back to normal
    LONGLONG end = lastTick + (LONGLONG)(target * double(g_qpf.QuadPart) / 1000.0);
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (t.QuadPart >= end) return;
    ++g_tcFrames;
    double left = double(end - t.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
    (void)left;
    PreciseWaitUntil(end);
}

static void InstallTCap()
{
    g_tcOn = IniInt(L"TraversalCap", L"Ativar", 0);
    if (!g_tcOn) return;
    int minV = IniInt(L"TraversalCap", L"MinVramMB", 3000);
    if (g_vramMB && g_vramMB < minV) { g_tcOn = 0; Log("tcap: off, %d MB VRAM < %d MB", g_vramMB, minV); return; }
    int pct = IniInt(L"TraversalCap", L"PorcentoFPS", 65); if (pct < 30) pct = 30; if (pct > 95) pct = 95;
    g_tcFactor = pct / 100.0;
    g_tcThresh = (LONGLONG)IniInt(L"TraversalCap", L"MBGatilho", 32) << 20;
    g_tcWin = IniInt(L"TraversalCap", L"JanelaMs", 250) / 1000.0;
    g_tcHold = IniInt(L"TraversalCap", L"SegurarMs", 1500) / 1000.0;
    g_tcPeak = IniInt(L"TraversalCap", L"TambemNoEngasgo", 1);
    g_tcRamp = IniInt(L"TraversalCap", L"RampaMs", 250) / 1000.0; if (g_tcRamp < 0.05) g_tcRamp = 0.05;
    g_tcPkgs = IniInt(L"TraversalCap", L"PacotesGatilho", 6);
    { int ps = IniInt(L"TraversalCap", L"PorcentoInicio", 65); if (ps < 30) ps = 30; if (ps > 95) ps = 95; g_tcFactorStart = ps / 100.0; }
    g_tcStartDur = IniInt(L"TraversalCap", L"InicioMs", 300) / 1000.0;
    g_tcBigPkgs = IniInt(L"TraversalCap", L"PacotesGrande", 300);
    g_tcBigPct = IniInt(L"TraversalCap", L"PorcentoGrande", 55); if (g_tcBigPct < 30) g_tcBigPct = 30;
    {
        wchar_t buf[256] = {}; GetPrivateProfileStringW(L"TraversalCap", L"Etapas", L"", buf, 256, g_ini);
        for (wchar_t* p = buf; *p && g_tcNSteps < 8; ) {
            int pct = 0, ms = 0; wchar_t* q = p;
            pct = (int)wcstol(q, &q, 10); if (*q != L':') break; ms = (int)wcstol(q + 1, &q, 10);
            if (pct < 30) pct = 30; if (pct > 99) pct = 99;
            g_tcStepPct[g_tcNSteps] = pct / 100.0; g_tcStepEnd[g_tcNSteps] = ms / 1000.0; ++g_tcNSteps;
            while (*q == L',' || *q == L' ') ++q; p = q;
        }
        if (g_tcNSteps) Log("tcap: new areas diluted in %d steps (%ls)", g_tcNSteps, buf);
    }
    {
        if (g_tcPkgs > 0 && EnsureFlushHook())
            Log("tcap: early trigger on, when %d or more packages of a new area are requested", g_tcPkgs);
        else g_tcPkgs = 0;
    }
    if (!PatchIat("KERNEL32.dll", "ReadFile", (void*)Hk_ExeReadFile, (void**)&o_ExeReadFile)) { g_tcOn = 0; Log("tcap: ReadFile hook failed, off"); return; }
    timeBeginPeriod(1);
    Log("tcap: on, %d%% of the frame rate while an area streams in (>= %d MB in %d ms) or after a hitch, for %.1f s",
        pct, (int)(g_tcThresh >> 20), (int)(g_tcWin * 1000), g_tcHold);
}
