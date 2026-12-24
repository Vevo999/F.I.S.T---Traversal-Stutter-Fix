// ---------------------------------------------------------------- v1.1: present-based frame timing + hitch profiler
// Included by main.cpp after the globals, Log() and IniInt().
#include "MinHook.h"
#include <winternl.h>

// ---- threads we watch
static volatile DWORD g_rtTid, g_rhiTid;

// ---- spikes (filled by Present hook and the game-thread pump hook, read by the reporter)
struct Spike { LONGLONG beg, end; double ms, median; char kind; };   // kind: 'F' frame (present), 'G' game-thread stall
static Spike g_spikes[64]; static volatile LONG g_spikeW, g_spikeR;
static CRITICAL_SECTION g_spikeCs;
static void PushSpike(LONGLONG beg, LONGLONG end, double ms, double median, char kind)
{
    EnterCriticalSection(&g_spikeCs);
    if (g_spikeW - g_spikeR < 64) { g_spikes[g_spikeW & 63] = { beg, end, ms, median, kind }; ++g_spikeW; }
    LeaveCriticalSection(&g_spikeCs);
}

// ---- frame statistics from Present
static double g_spikeMinMs = 15, g_spikeFactor = 2.5;
static CRITICAL_SECTION g_frameCs;
static LONGLONG g_lastPresent;
static uint32_t g_fhist[1000];          // 0.1 ms buckets up to 100 ms
static uint64_t g_fcount; static double g_fsum; static double g_fmax; static uint32_t g_fspikes, g_fspikesTotal;
static double g_nextFrameSummary = 0;
static DWORD g_presentTid;              // thread that presents most (game RHI or frame generation)

#include <psapi.h>
#include <dxgi1_4.h>
static void VramNow(int& useMB, int& budgetMB)
{
    useMB = budgetMB = 0;
    HMODULE dx = GetModuleHandleW(L"dxgi.dll"); if (!dx) return;
    auto create = (HRESULT(WINAPI*)(REFIID, void**))GetProcAddress(dx, "CreateDXGIFactory1");
    IDXGIFactory1* f = nullptr; if (!create || FAILED(create(__uuidof(IDXGIFactory1), (void**)&f)) || !f) return;
    IDXGIAdapter1* a = nullptr; UINT64 best = 0;
    for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        IDXGIAdapter3* a3 = nullptr; DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
        if (d.DedicatedVideoMemory > best && SUCCEEDED(a->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&a3)) && a3) {
            DXGI_QUERY_VIDEO_MEMORY_INFO mi = {};
            if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi))) { best = d.DedicatedVideoMemory; useMB = (int)(mi.CurrentUsage >> 20); budgetMB = (int)(mi.Budget >> 20); }
            a3->Release();
        }
        a->Release();
    }
    f->Release();
}
// process RAM (private bytes) and this process's video memory use, in MB
static void MemNow(int& ramMB, int& vramMB)
{
    ramMB = 0; int b; VramNow(vramMB, b);
    PROCESS_MEMORY_COUNTERS_EX pm = { sizeof pm };
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof pm)) ramMB = (int)(pm.PrivateUsage >> 20);
}

static void FrameSummary(double now)
{
    if (g_fcount < 10) return;
    CubeReport(); BarReport();
    auto pct = [&](double p) { uint64_t target = (uint64_t)(g_fcount * p), acc = 0;
        for (int i = 0; i < 1000; ++i) { acc += g_fhist[i]; if (acc > target) return (i + 0.5) / 10.0; } return 100.0; };
    double avg = g_fsum / g_fcount;
    Log("frames: %llu frames in the last %.0f s, avg %.2f ms (%.0f fps), median %.2f ms, 99%% %.2f ms (1%% low %.0f fps), 99.9%% %.2f ms, "
        "max %.1f ms, spikes %u (session %u), async frees %lld (%lld MB)",
        (unsigned long long)g_fcount, g_fsum / 1000.0, avg, 1000.0 / avg, pct(0.5), pct(0.99), 1000.0 / pct(0.99), pct(0.999), g_fmax,
        g_fspikes, g_fspikesTotal, (long long)g_freeCount, (long long)(g_freeBytes >> 20));
    { int r, v; MemNow(r, v); Log("memory: game uses %d MB RAM, %d MB video memory", r, v); }
    memset(g_fhist, 0, sizeof g_fhist); g_fcount = 0; g_fsum = 0; g_fmax = 0; g_fspikes = 0;
    (void)now;
}

static void OnPresent()
{
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    EnterCriticalSection(&g_frameCs);
    if (g_lastPresent) {
        double ms = double(t.QuadPart - g_lastPresent) * 1000.0 / double(g_qpf.QuadPart);
        if (ms < 1000) {
            ++g_fcount; g_fsum += ms; if (ms > g_fmax) g_fmax = ms;
            int b = (int)(ms * 10); if (b > 999) b = 999; ++g_fhist[b];
            // slow-moving median estimate
            g_medianMs += (ms > g_medianMs ? 0.02 : -0.02) * (g_medianMs < 1 ? 1 : 1);
            if (g_medianMs < 0.5) g_medianMs = 0.5;
            double thr = g_medianMs * g_spikeFactor; if (thr < g_spikeMinMs) thr = g_spikeMinMs;
            if (ms >= thr && g_monitor) { ++g_fspikes; ++g_fspikesTotal; PushSpike(g_lastPresent, t.QuadPart, ms, g_medianMs, 'F'); }
        }
    }
    g_lastPresent = t.QuadPart;
    double now = double(t.QuadPart - g_qpc0.QuadPart) / double(g_qpf.QuadPart);
    if (g_nextFrameSummary == 0) g_nextFrameSummary = now + g_summarySec;
    if (now >= g_nextFrameSummary) { FrameSummary(now); g_nextFrameSummary = now + g_summarySec; }
    LeaveCriticalSection(&g_frameCs);
}

typedef HRESULT(STDMETHODCALLTYPE* Present_t)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* Present1_t)(IDXGISwapChain*, UINT, UINT, const void*);
static Present_t o_Present; static Present1_t o_Present1;
static volatile DWORD g_inPresentTid;   // Present may call Present1 inside DXGI: count each frame once
static HRESULT STDMETHODCALLTYPE Hk_Present(IDXGISwapChain* sc, UINT sync, UINT flags)
{
    DWORD me = GetCurrentThreadId();
    bool outer = g_inPresentTid != me;
    if (outer) g_inPresentTid = me;
    HRESULT hr = o_Present(sc, sync, flags);
    if (outer) { g_inPresentTid = 0; if (!(flags & DXGI_PRESENT_TEST)) OnPresent(); }
    return hr;
}
static HRESULT STDMETHODCALLTYPE Hk_Present1(IDXGISwapChain* sc, UINT sync, UINT flags, const void* p)
{
    DWORD me = GetCurrentThreadId();
    bool outer = g_inPresentTid != me;
    if (outer) g_inPresentTid = me;
    HRESULT hr = o_Present1(sc, sync, flags, p);
    if (outer) { g_inPresentTid = 0; if (!(flags & DXGI_PRESENT_TEST)) OnPresent(); }
    return hr;
}

static volatile LONG g_presentHooked;
static void HookSwapChain(IUnknown* sc)
{
    if (!sc || InterlockedCompareExchange(&g_presentHooked, 1, 0) != 0) return;
    void** vt = *(void***)sc;
    bool ok = MH_CreateHook(vt[8], (void*)Hk_Present, (void**)&o_Present) == MH_OK && MH_EnableHook(vt[8]) == MH_OK;
    IDXGISwapChain1* sc1 = nullptr;
    if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1)) && sc1) {
        void** vt1 = *(void***)sc1;
        if (MH_CreateHook(vt1[22], (void*)Hk_Present1, (void**)&o_Present1) == MH_OK) MH_EnableHook(vt1[22]);
        sc1->Release();
    }
    Log("frames: present hook %s (frame times measured at the screen, frame generation included)", ok ? "on" : "FAILED");
}

typedef HRESULT(STDMETHODCALLTYPE* CreateSwapChain_t)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
typedef HRESULT(STDMETHODCALLTYPE* CreateSwapChainForHwnd_t)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                            const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
static CreateSwapChain_t o_CreateSwapChain; static CreateSwapChainForHwnd_t o_CreateSwapChainForHwnd;
static HRESULT STDMETHODCALLTYPE Hk_CreateSwapChain(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out)
{
    HRESULT hr = o_CreateSwapChain(f, dev, d, out);
    if (SUCCEEDED(hr) && out && *out) HookSwapChain(*out);
    return hr;
}
static HRESULT STDMETHODCALLTYPE Hk_CreateSwapChainForHwnd(IDXGIFactory2* f, IUnknown* dev, HWND w, const DXGI_SWAP_CHAIN_DESC1* d,
                                                           const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fd, IDXGIOutput* o, IDXGISwapChain1** out)
{
    HRESULT hr = o_CreateSwapChainForHwnd(f, dev, w, d, fd, o, out);
    if (SUCCEEDED(hr) && out && *out) HookSwapChain(*out);
    return hr;
}

typedef void (*EngineTick_t)(void*);
static EngineTick_t o_EngineTick;
static LONGLONG g_lastTick;
static void GpuFrame(bool spike, double ms, double median);
static void WarmFrame();
static void TCapFrame(LONGLONG lastTick, double ms);
static double g_tcLastMs;
static double g_asActMin, g_asActMax;                     // 1.21.8 [Carregamento] AtoresMinUs / AtoresMaxUs, ms; 0 = 2/3 of the loading budget
static void PopinFrame(double ms); static void LightReport(); static void EarlyReport();
// 1.15.21 [Carregamento] StreamingAdaptativo: the streaming budget per frame follows the real frame time
// (s.AsyncLoadingTimeLimit = Parte% of the average frame, between MinMs and MaxMs; actors update = 2/3 of it)
// and drops to MinMs for 1 s right after a spike, so a slow frame is not followed by more loading work.
static int g_asOn = -1; static double g_asPart = 0.45, g_asMin = 1.0, g_asMax = 8.0, g_asEma, g_asCur;
static LONG64 g_asFrame, g_asLastSpike = -1000;
static void* g_asLoad; static void* g_asActors;
static void AdaptStream(double ms)
{
    if (g_asOn < 0) {
        g_asOn = IniInt(L"Carregamento", L"StreamingAdaptativo", 0);
        g_asPart = IniInt(L"Carregamento", L"StreamingParte", 45) / 100.0;
        g_asMin = IniInt(L"Carregamento", L"StreamingMinUs", 1000) / 1000.0;
        g_asMax = IniInt(L"Carregamento", L"StreamingMaxUs", 8000) / 1000.0;
        g_asActMax = IniInt(L"Carregamento", L"AtoresMaxUs", 0) / 1000.0; g_asActMin = std::min(g_asActMax, IniInt(L"Carregamento", L"AtoresMinUs", 1000) / 1000.0);
    }
    if (!g_asOn || !g_tcArmed || !g_cmSlot || !*g_cmSlot) return;
    if (!g_asLoad) {
        g_asLoad = FindCVar(*g_cmSlot, L"s.AsyncLoadingTimeLimit"); g_asActors = FindCVar(*g_cmSlot, L"s.LevelStreamingActorsUpdateTimeLimit");
        if (!g_asLoad) { g_asOn = 0; Log("streaming: s.AsyncLoadingTimeLimit not found, adaptive budget off"); return; }
        Log("streaming: adaptive budget on (%.0f%% of the frame, %.2f-%.2f ms, minimum for 1 s after a spike)", g_asPart * 100, g_asMin, g_asMax);
    }
    if (ms > 250) return;
    ++g_asFrame;
    if (g_asEma > 0 && ms > g_asEma * 1.8 && ms > g_asEma + 4) g_asLastSpike = g_asFrame;
    g_asEma = g_asEma == 0 ? ms : g_asEma * 0.9 + ms * 0.1;
    if (g_asFrame % 15) return;
    double lim = (g_asFrame - g_asLastSpike < 120) ? g_asMin : g_asEma * g_asPart;
    if (lim < g_asMin) lim = g_asMin; if (lim > g_asMax) lim = g_asMax;
    lim = floor(lim * 4 + 0.5) / 4;
    if (fabs(lim - g_asCur) < 0.25) return;
    g_asCur = lim;
    typedef void (*SetFn)(void*, const wchar_t*, uint32_t);
    wchar_t b[32]; swprintf(b, 32, L"%.2f", lim);
    ((SetFn)(*(void***)g_asLoad)[kVtSet])(g_asLoad, b, ECVF_SetByCode);
    if (g_asActors) { swprintf(b, 32, L"%.2f", g_asActMax > 0 ? (lim <= g_asMin ? g_asActMin : g_asActMax) : lim * 0.66 < 1.0 ? 1.0 : lim * 0.66); ((SetFn)(*(void***)g_asActors)[kVtSet])(g_asActors, b, ECVF_SetByCode); }
    static int nLog; if (nLog++ < 20) Log("streaming: budget %.2f ms (frame %.2f ms)", lim, g_asEma);
}

static void Hk_EngineTick(void* loop)
{
    TCapFrame(g_lastTick, g_tcLastMs);
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (g_lastTick) {
        // one game frame = from one FEngineLoop::Tick to the next (game thread work + waiting for render thread / GPU)
        double ms = double(t.QuadPart - g_lastTick) * 1000.0 / double(g_qpf.QuadPart);
        g_tcLastMs = ms;
        EnterCriticalSection(&g_frameCs);
        if (ms < 1000) {
            ++g_fcount; g_fsum += ms; if (ms > g_fmax) g_fmax = ms;
            int b = (int)(ms * 10); if (b > 999) b = 999; ++g_fhist[b];
            g_medianMs += (ms > g_medianMs ? 0.02 : -0.02);
            if (g_medianMs < 0.5) g_medianMs = 0.5;
            double thr = g_medianMs * g_spikeFactor; if (thr < g_spikeMinMs) thr = g_spikeMinMs;
            bool spk = ms >= thr && g_monitor;
            if (spk) { ++g_fspikes; ++g_fspikesTotal; PushSpike(g_lastTick, t.QuadPart, ms, g_medianMs, 'F'); }
            GpuFrame(spk, ms, g_medianMs);
            AdaptStream(ms); PopinFrame(ms); LightReport(); EarlyReport();
        }
        double now = double(t.QuadPart - g_qpc0.QuadPart) / double(g_qpf.QuadPart);
        if (g_nextFrameSummary == 0) g_nextFrameSummary = now + g_summarySec;
        if (now >= g_nextFrameSummary) { FrameSummary(now); g_nextFrameSummary = now + g_summarySec; }
        LeaveCriticalSection(&g_frameCs);
    }
    g_lastTick = t.QuadPart;
    WarmFrame();
    o_EngineTick(loop);
}

static void HookEngineTick()
{
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    static const uint8_t expect[] = { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54 };
    uint8_t* fn = g_base + 0x83AD10;    // FEngineLoop::Tick in the Steam build
    if (nt->FileHeader.TimeDateStamp != 0x63648FAE || memcmp(fn, expect, sizeof expect) != 0) { Log("frames: FEngineLoop::Tick not found in this build, frame timing off"); return; }
    if (MH_CreateHook(fn, (void*)Hk_EngineTick, (void**)&o_EngineTick) == MH_OK && MH_EnableHook(fn) == MH_OK)
    { g_tickHooked = true; Log("frames: game frame hook on (FEngineLoop::Tick)"); }
    else Log("frames: game frame hook failed");
}

static void HookDxgiFactory()
{
    HMODULE dx = LoadLibraryW(L"dxgi.dll");
    auto create = dx ? (HRESULT(WINAPI*)(REFIID, void**))GetProcAddress(dx, "CreateDXGIFactory1") : nullptr;
    IDXGIFactory2* f = nullptr;
    if (!create || FAILED(create(__uuidof(IDXGIFactory2), (void**)&f)) || !f) { Log("frames: no DXGI factory, frame timing off"); return; }
    void** vt = *(void***)f;
    int n = 0;
    if (MH_CreateHook(vt[10], (void*)Hk_CreateSwapChain, (void**)&o_CreateSwapChain) == MH_OK && MH_EnableHook(vt[10]) == MH_OK) ++n;
    if (MH_CreateHook(vt[15], (void*)Hk_CreateSwapChainForHwnd, (void**)&o_CreateSwapChainForHwnd) == MH_OK && MH_EnableHook(vt[15]) == MH_OK) ++n;
    f->Release();
    Log("frames: swap chain creation hooks %d of 2", n);
}

// ---- sampling profiler
struct Sample { LONGLONG qpc; uint16_t n; uintptr_t pc[14]; };
struct Ring { DWORD tid; Sample s[1024]; volatile LONG w; uintptr_t stackBase; };
static Ring* g_rings[3];                  // 0 game thread, 1 render thread, 2 RHI thread
static const char* kThreadName[3] = { "GameThread", "RenderThread", "RHIThread" };
static int g_profIntervalMs = 2;
static bool g_profOn;
static uint8_t* g_stackCopy;              // 128 KB scratch
static const size_t kCopy = 64 * 1024;

typedef NTSTATUS(NTAPI* NtQIT_t)(HANDLE, int, PVOID, ULONG, PULONG);
static uintptr_t ThreadStackBase(HANDLE h)
{
    static NtQIT_t q = (NtQIT_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    struct { NTSTATUS st; PVOID teb; CLIENT_ID cid; ULONG_PTR aff; LONG pri, basePri; } tbi;
    if (!q || q(h, 0, &tbi, sizeof tbi, nullptr) != 0 || !tbi.teb) return 0;
    return ((NT_TIB*)tbi.teb)->StackBase ? (uintptr_t)((NT_TIB*)tbi.teb)->StackBase : 0;
}

// The unwinder can read outside the copy when a frame of the sampled thread is odd (kernel callbacks,
// far register saves). Such a read must never take the game down: a vectored handler sends this thread
// back to the point saved before the unwind, and the sample keeps only the frames found so far.
static CONTEXT g_unwRecover;
static volatile LONG g_unwGuard, g_unwFault, g_unwFaults;
static DWORD g_unwTid;
static LONG CALLBACK UnwindGuardVeh(EXCEPTION_POINTERS* e)
{
    if (g_unwGuard && GetCurrentThreadId() == g_unwTid && e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        g_unwGuard = 0; g_unwFault = 1; InterlockedIncrement(&g_unwFaults);
        *e->ContextRecord = g_unwRecover;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
static bool InCopy(uintptr_t p, size_t need) { return p >= (uintptr_t)g_stackCopy && p + need <= (uintptr_t)g_stackCopy + kCopy; }

static void UnwindCopy(CONTEXT* ctx, Sample* s, uintptr_t rsp, size_t len);
static void SampleThread(Ring* r)
{
    if (!r->tid) return;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, r->tid);
    if (!h) { r->tid = 0; return; }
    if (!r->stackBase) r->stackBase = ThreadStackBase(h);
    CONTEXT ctx; ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    size_t len = 0; uintptr_t rsp = 0;
    if (SuspendThread(h) != (DWORD)-1) {
        if (GetThreadContext(h, &ctx)) {
            rsp = ctx.Rsp;
            if (r->stackBase > rsp) { len = r->stackBase - rsp; if (len > kCopy) len = kCopy; memcpy(g_stackCopy, (void*)rsp, len); }
        }
        ResumeThread(h);
    }
    CloseHandle(h);
    if (!rsp) return;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    Sample& s = r->s[r->w & 1023];
    s.qpc = t.QuadPart; s.n = 0;
    s.pc[s.n++] = ctx.Rip;
    if (!len) { InterlockedIncrement(&r->w); return; }
    g_unwFault = 0;
    UnwindCopy(&ctx, &s, rsp, len);
    InterlockedIncrement(&r->w);
}
static __attribute__((noinline)) void UnwindCopyBody(CONTEXT& ctx, Sample& s, uintptr_t rsp, size_t len)
{
    // unwind on the copy: move the stack pointer and every register that points into the stack
    intptr_t delta = (intptr_t)g_stackCopy - (intptr_t)rsp;
    DWORD64* regs[] = { &ctx.Rbp, &ctx.Rbx, &ctx.Rsi, &ctx.Rdi, &ctx.R12, &ctx.R13, &ctx.R14, &ctx.R15 };
    for (auto p : regs) if (*p >= rsp && *p < rsp + len) *p += delta;
    ctx.Rsp += delta;
    for (int depth = 0; depth < 40 && s.n < 14; ++depth) {
        if (!InCopy(ctx.Rsp, 8) || ctx.Rsp > (uintptr_t)g_stackCopy + len) break;
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
        if (!fe) {
            ctx.Rip = *(DWORD64*)ctx.Rsp; ctx.Rsp += 8;
        } else {
            // a function with a frame register: that register must point into the copy too
            uint8_t* ui = (uint8_t*)(imageBase + fe->UnwindData);
            int fr = ui[3] & 0x0F;
            if (fr) {
                DWORD64 v = (&ctx.Rax)[fr];
                if (!InCopy(v, 8)) break;
            }
            if (!InCopy(ctx.Rsp, 16 * 1024)) break;
            PVOID hd; DWORD64 est;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fe, &ctx, &hd, &est, nullptr);
        }
        if (ctx.Rip < 0x10000) break;
        s.pc[s.n++] = ctx.Rip;
    }
}
static __attribute__((noinline)) void UnwindCopy(CONTEXT* ctx, Sample* s, uintptr_t rsp, size_t len)
{
    static CONTEXT work;   // the unwind works on a copy so a fault leaves nothing half done that matters
    work = *ctx;
    g_unwTid = GetCurrentThreadId();
    RtlCaptureContext(&g_unwRecover);
    if (g_unwFault) { g_unwFault = 0; if (g_unwFaults <= 3) Log("profiler: a stack could not be read to the end (fault %ld caught, the game keeps running)", g_unwFaults); return; }   // came back here from the guard: keep the frames found so far
    g_unwGuard = 1;
    UnwindCopyBody(work, *s, rsp, len);
    g_unwGuard = 0;
}

// address -> "module+0xRVA" (function start for the game's exe)
// nearest exported function at or below an offset in a loaded module (no symbol files needed)
static bool NearestExport(HMODULE m, DWORD off, char* out, size_t n, DWORD* delta)
{
    {
        auto b = (uint8_t*)m;
        auto nt = (IMAGE_NT_HEADERS64*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
        auto& dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!dd.VirtualAddress) return false;
        auto ed = (IMAGE_EXPORT_DIRECTORY*)(b + dd.VirtualAddress);
        auto fns = (DWORD*)(b + ed->AddressOfFunctions);
        auto names = (DWORD*)(b + ed->AddressOfNames);
        auto ords = (WORD*)(b + ed->AddressOfNameOrdinals);
        DWORD best = 0; int bi = -1;
        for (DWORD i = 0; i < ed->NumberOfNames; ++i) {
            DWORD r = fns[ords[i]];
            if (r >= dd.VirtualAddress && r < dd.VirtualAddress + dd.Size) continue;   // forwarder
            if (r <= off && r >= best) { best = r; bi = (int)i; }
        }
        if (bi < 0 || off - best > 0x4000) return false;
        snprintf(out, n, "%s", (const char*)(b + names[bi]));
        *delta = off - best;
        return true;
    }
}

static void Describe(uintptr_t pc, char* out, size_t n, uintptr_t* key)
{
    if ((uint8_t*)pc >= g_base && (uint8_t*)pc < g_base + g_imageSize) {
        DWORD64 ib; PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(pc, &ib, nullptr);
        uintptr_t fn = fe ? (uintptr_t)(ib + fe->BeginAddress) : pc;
        // follow chained entries to the real start
        if (fe) {
            uint8_t* ui = (uint8_t*)(ib + fe->UnwindData);
            while (ui[0] & (UNW_FLAG_CHAININFO << 3)) {
                int cnt = ui[2]; cnt = (cnt + 1) & ~1;
                PRUNTIME_FUNCTION ch = (PRUNTIME_FUNCTION)(ui + 4 + cnt * 2);
                fn = (uintptr_t)(ib + ch->BeginAddress);
                ui = (uint8_t*)(ib + ch->UnwindData);
            }
        }
        if (key) *key = fn;
        snprintf(out, n, "game+0x%llX", (unsigned long long)(fn - (uintptr_t)g_base));
        return;
    }
    HMODULE m = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)pc, &m) && m) {
        wchar_t p[MAX_PATH]; GetModuleFileNameW(m, p, MAX_PATH);
        const wchar_t* nm = wcsrchr(p, L'\\'); nm = nm ? nm + 1 : p;
        // group a module's addresses by 4 KB page: enough to tell its functions apart, no symbols needed
        uintptr_t off = (pc - (uintptr_t)m);
        if (key) *key = pc & ~(uintptr_t)0xFFF;
        // Windows modules: name the exported function (NtWaitForSingleObject, NtUserGetDC...) so the log says what it waited on
        char ex[64]; DWORD exOff;
        if (wcsstr(p, L"\\System32\\") || wcsstr(p, L"\\system32\\") || wcsstr(p, L"\\SYSTEM32\\")) {
            if (NearestExport(m, (DWORD)off, ex, sizeof ex, &exOff)) {
                if (key) *key = pc - exOff;
                snprintf(out, n, "%ls!%s+0x%lX", nm, ex, exOff);
                return;
            }
        }
        snprintf(out, n, "%ls+0x%llX", nm, (unsigned long long)off);
        return;
    }
    if (key) *key = pc;
    snprintf(out, n, "0x%llX", (unsigned long long)pc);
}

struct Count { uintptr_t key, pc; int n; };
static void AddCount(Count* c, int& nc, int cap, uintptr_t key, uintptr_t pc)
{
    for (int i = 0; i < nc; ++i) if (c[i].key == key) { ++c[i].n; return; }
    if (nc < cap) c[nc++] = { key, pc, 1 };
}

static int g_maxReports = 300, g_reports;
static void ReportSpike(const Spike& sp)
{
    double at = double(sp.end - g_qpc0.QuadPart) / double(g_qpf.QuadPart);
    Log("SPIKE %s %.1f ms at %.2f s (normal frame %.1f ms)", sp.kind == 'F' ? "frame" : sp.kind == 'R' ? "render/GPU stall (gap between GPU submissions)" : "game-thread stall", sp.ms, at, sp.median);
    if (!g_profOn) return;
    static Count self[64], incl[256];
    for (int t = 0; t < 3; ++t) {
        Ring* r = g_rings[t];
        if (!r || !r->tid) continue;
        int ns = 0, nself = 0, nincl = 0;
        LONG w = r->w;
        for (int i = 0; i < 1024; ++i) {
            const Sample& s = r->s[(w - 1 - i) & 1023];
            if (s.qpc < sp.beg) break;
            if (s.qpc > sp.end || !s.n) continue;
            ++ns;
            uintptr_t keys[14]; char tmp[8];
            for (int k = 0; k < s.n; ++k) Describe(s.pc[k], tmp, sizeof tmp, &keys[k]);
            AddCount(self, nself, 64, keys[0], s.pc[0]);
            for (int k = 0; k < s.n; ++k) {
                bool dup = false; for (int j = 0; j < k; ++j) if (keys[j] == keys[k]) dup = true;
                if (!dup) AddCount(incl, nincl, 256, keys[k], s.pc[k]);
            }
        }
        if (!ns) continue;
        auto sortc = [](Count* c, int n) { for (int i = 1; i < n; ++i) for (int j = i; j > 0 && c[j].n > c[j - 1].n; --j) { Count x = c[j]; c[j] = c[j - 1]; c[j - 1] = x; } };
        sortc(self, nself); sortc(incl, nincl);
        char line[1800]; int L = snprintf(line, sizeof line, "  %s: %d samples | busy in:", kThreadName[t], ns);
        for (int i = 0; i < nself && i < 6 && L < 1500; ++i) { char d[96]; Describe(self[i].pc, d, sizeof d, nullptr); L += snprintf(line + L, sizeof line - L, " %s(%d)", d, self[i].n); }
        Log("%s", line);
        L = snprintf(line, sizeof line, "  %s: stack:", kThreadName[t]);
        for (int i = 0; i < nincl && i < 14 && L < 1500; ++i) { char d[96]; Describe(incl[i].pc, d, sizeof d, nullptr); L += snprintf(line + L, sizeof line - L, " %s(%d)", d, incl[i].n); }
        Log("%s", line);
    }
}

static DWORD WINAPI ProfilerThread(LPVOID)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    timeBeginPeriod(1);
    g_stackCopy = (uint8_t*)VirtualAlloc(nullptr, 1024 * 1024, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);   // room for far reads past the copy
    AddVectoredExceptionHandler(1, UnwindGuardVeh);
    for (int i = 0; i < 3; ++i) g_rings[i] = (Ring*)VirtualAlloc(nullptr, sizeof(Ring), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_stackCopy || !g_rings[2]) { g_profOn = false; return 0; }
    g_rings[0]->tid = g_mainTid;
    LONGLONG pendingUntil = 0;
    for (;;) {
        if (g_profOn) {
            if (g_rings[1]->tid != g_rtTid) { g_rings[1]->tid = g_rtTid; g_rings[1]->stackBase = 0; }
            if (g_rings[2]->tid != g_rhiTid) { g_rings[2]->tid = g_rhiTid; g_rings[2]->stackBase = 0; }
            for (int i = 0; i < 3; ++i) SampleThread(g_rings[i]);
        }
        // report spikes a little after they end, outside of any suspension
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        while (g_spikeR != g_spikeW) {
            Spike sp = g_spikes[g_spikeR & 63];
            if (t.QuadPart - sp.end < g_qpf.QuadPart / 50) break;     // 20 ms later
            InterlockedIncrement(&g_spikeR);
            if (sp.end <= pendingUntil && sp.kind == 'G') continue;    // already covered by a frame spike
            if (g_reports < g_maxReports) { ++g_reports; ReportSpike(sp); }
            if (sp.kind == 'F') pendingUntil = sp.end;
        }
        Sleep(g_profIntervalMs);
    }
}
