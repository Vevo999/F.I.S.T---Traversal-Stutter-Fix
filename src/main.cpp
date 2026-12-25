#include <cmath>
// FISTStutterFix 1.0 - traversal stutter reduction for F.I.S.T.: Forged In Shadow Torch (UE 4.26, Steam)
// Loaded as an .asi plugin by Ultimate ASI Loader (dsound.dll / version.dll / winmm.dll ...).
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <mmsystem.h>
#include <dxgi1_2.h>
#include <d3d12.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
#include <string.h>
#include <vector>
#include <string>

#define FIX_VERSION "1.24.0"

// ---------------------------------------------------------------- globals
static HMODULE g_self;
static uint8_t* g_base;
static size_t g_imageSize;
static uint8_t* g_textBeg; static uint8_t* g_textEnd;
static DWORD g_mainTid;
static wchar_t g_dir[MAX_PATH];
static wchar_t g_ini[MAX_PATH];
static LARGE_INTEGER g_qpf, g_qpc0;

static double NowSec() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return double(t.QuadPart - g_qpc0.QuadPart) / double(g_qpf.QuadPart); }

// ---------------------------------------------------------------- log
static CRITICAL_SECTION g_logCs;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static void Log(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[2048];
    int n = snprintf(buf, sizeof buf, "[%9.2fs] ", NowSec());
    va_list ap; va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof buf - n - 3, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    n += (m < (int)(sizeof buf - n - 3)) ? m : (int)(sizeof buf - n - 3);
    buf[n++] = '\r'; buf[n++] = '\n';
    EnterCriticalSection(&g_logCs);
    DWORD w; WriteFile(g_log, buf, n, &w, nullptr);
    LeaveCriticalSection(&g_logCs);
}

// ---------------------------------------------------------------- ini
static int IniInt(const wchar_t* sec, const wchar_t* key, int def) { return (int)GetPrivateProfileIntW(sec, key, def, g_ini); }

// default ini embedded (written if the file is missing)
extern const char g_defaultIni[];
extern const size_t g_defaultIniSize;

// ---------------------------------------------------------------- IAT hook
static void** FindIat(const char* dll, const char* func)
{
    auto dos = (IMAGE_DOS_HEADER*)g_base;
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + dos->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(g_base + dir.VirtualAddress); imp->Name; ++imp) {
        if (_stricmp((const char*)(g_base + imp->Name), dll) != 0) continue;
        if (!imp->OriginalFirstThunk) continue;
        auto names = (IMAGE_THUNK_DATA64*)(g_base + imp->OriginalFirstThunk);
        auto addrs = (IMAGE_THUNK_DATA64*)(g_base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++addrs) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            auto ibn = (IMAGE_IMPORT_BY_NAME*)(g_base + names->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, func) == 0) return (void**)&addrs->u1.Function;
        }
    }
    return nullptr;
}
static bool PatchIat(const char* dll, const char* func, void* hook, void** orig)
{
    void** slot = FindIat(dll, func);
    if (!slot) { Log("hook: %s!%s not imported by the game", dll, func); return false; }
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    *orig = *slot;
    *slot = hook;
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

// ---------------------------------------------------------------- VRAM tier
struct Tier { int minMB; int pool, temp, rtpool, shadow, skin; };
static const Tier kTiers[] = {
    //  VRAM>=   texPool  tempMem RTpoolMin shadowCache skinCache
    {      0,     1000,     50,    300,      150,       128 },
    {   5000,     1800,     64,    400,      200,       192 },
    {   7000,     2500,     96,    500,      300,       256 },
    {   9000,     3500,    128,    600,      400,       256 },
    {  11000,     4500,    160,    800,      500,       384 },
    {  14000,     6000,    192,   1000,      600,       512 },
    {  18000,     8000,    256,   1200,      800,       768 },
    {  26000,    10000,    256,   1500,     1000,      1024 },
};
static int g_vramMB;
static const Tier* g_tier = &kTiers[0];

static void DetectVram()
{
    int ov = IniInt(L"Motor", L"VramOverrideMB", 0);
    if (ov > 0) { g_vramMB = ov; }
    else {
        HMODULE dx = LoadLibraryW(L"dxgi.dll");
        auto create = dx ? (HRESULT(WINAPI*)(REFIID, void**))GetProcAddress(dx, "CreateDXGIFactory1") : nullptr;
        IDXGIFactory1* f = nullptr;
        if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void**)&f)) && f) {
            IDXGIAdapter1* a = nullptr;
            for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
                DXGI_ADAPTER_DESC1 d;
                if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                    int mb = (int)(d.DedicatedVideoMemory >> 20);
                    if (mb > g_vramMB) {
                        g_vramMB = mb;
                        char name[128]; WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, nullptr, nullptr);
                        Log("vram: adapter '%s' vendor 0x%04X, %d MB dedicated", name, d.VendorId, mb);
                    }
                }
                a->Release();
            }
            f->Release();
        }
    }
    for (auto& t : kTiers) if (g_vramMB >= t.minMB) g_tier = &t;
    Log("vram: %d MB%s -> auto values: r.Streaming.PoolSize=%d r.Streaming.MaxTempMemoryAllowed=%d r.RenderTargetPoolMin=%d "
        "r.Shadow.WholeSceneShadowCacheMb=%d r.SkinCache.SceneMemoryLimitInMB=%d D3D12.ResidencyManagement=%s",
        g_vramMB, ov > 0 ? " (VramOverrideMB)" : "", g_tier->pool, g_tier->temp, g_tier->rtpool, g_tier->shadow, g_tier->skin,
        g_vramMB >= 12000 ? "0" : "(game default)");
}

// ---------------------------------------------------------------- console variables
// IConsoleManager (UE 4.26): vtable +0xB0 FindConsoleVariable(const TCHAR*, bool)
// IConsoleVariable: vtable +0x80 Set(const TCHAR*, EConsoleVariableFlags)
static const uint32_t ECVF_SetByCode = 0x08000000;
static const size_t kVtFind = 0xB0 / 8, kVtSet = 0x80 / 8;
static void** g_cmSlot;            // &ConsoleManagerSingleton

struct CVar { wchar_t name[96]; wchar_t value[64]; bool done; bool skip; };
static CVar g_cvars[256];
static int g_ncvars, g_cvarsLeft;
static volatile LONG g_gameThreadPumping;
static CRITICAL_SECTION g_cvarCs;

static bool InText(void* p) { return (uint8_t*)p >= g_textBeg && (uint8_t*)p < g_textEnd; }
static bool InImage(void* p) { return (uint8_t*)p >= g_base && (uint8_t*)p < g_base + g_imageSize; }

static bool LocateConsoleManager()
{
    const wchar_t* key = L"s.AsyncLoadingTimeLimit";
    const size_t keyBytes = (wcslen(key) + 1) * 2;
    // 1) known location in the Steam build (timestamp 0x63648FAE)
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp == 0x63648FAE) {
        uint8_t* p = g_base + 0x7C4054;      // mov rcx,[ConsoleManagerSingleton]
        uint8_t* q = g_base + 0x7C4085;      // lea rdx,[L"s.AsyncLoadingTimeLimit"]
        if (p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x0D && p[7] == 0x48 && p[8] == 0x85 && p[9] == 0xC9 &&
            q[0] == 0x48 && q[1] == 0x8D && q[2] == 0x15) {
            uint8_t* str = q + 7 + *(int32_t*)(q + 3);
            if (InImage(str) && memcmp(str, key, keyBytes) == 0) {
                g_cmSlot = (void**)(p + 7 + *(int32_t*)(p + 3));
                Log("cvars: console manager at game+0x%llX (known build)", (unsigned long long)((uint8_t*)g_cmSlot - g_base));
                return true;
            }
        }
        Log("cvars: known build but bytes differ, scanning");
    } else {
        Log("cvars: unknown game build (timestamp 0x%08X), scanning", nt->FileHeader.TimeDateStamp);
    }
    // 2) generic: find the string, then the code that registers it
    uint8_t* str = nullptr;
    for (uint8_t* s = g_base; s + keyBytes < g_base + g_imageSize; s += 2) {
        if (s < g_textEnd && s >= g_textBeg) { s = (uint8_t*)(((uintptr_t)g_textEnd + 0xFFF) & ~(uintptr_t)0xFFF) - 2; continue; }
        if (((uintptr_t)s & 0xFFF) == 0) {
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery(s, &mbi, sizeof mbi)) break;
            if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
                s = (uint8_t*)mbi.BaseAddress + mbi.RegionSize - 2; continue;
            }
        }
        if (*(uint16_t*)s == 's' && memcmp(s, key, keyBytes) == 0) { str = s; break; }
    }
    if (!str) { Log("cvars: string not found"); return false; }
    for (uint8_t* c = g_textBeg; c + 7 < g_textEnd; ++c) {
        if (c[0] == 0x48 && c[1] == 0x8D && c[2] == 0x15 && c + 7 + *(int32_t*)(c + 3) == str) {
            for (uint8_t* b = c - 10; b > c - 80; --b) {
                if (b[0] == 0x48 && b[1] == 0x8B && b[2] == 0x0D && b[7] == 0x48 && b[8] == 0x85 && b[9] == 0xC9) {
                    void** slot = (void**)(b + 7 + *(int32_t*)(b + 3));
                    if (InImage(slot)) {
                        g_cmSlot = slot;
                        Log("cvars: console manager at game+0x%llX (scan)", (unsigned long long)((uint8_t*)slot - g_base));
                        return true;
                    }
                }
            }
        }
    }
    Log("cvars: console manager not found, engine settings disabled");
    return false;
}

static void* ConsoleManager()
{
    if (!g_cmSlot) return nullptr;
    void* cm = *(void* volatile*)g_cmSlot;
    if (!cm) return nullptr;
    void** vt = *(void***)cm;
    if (!InImage(vt) || !InText(vt[kVtFind])) return nullptr;
    return cm;
}

static void* FindCVar(void* cm, const wchar_t* name)
{
    typedef void* (*FindFn)(void*, const wchar_t*, bool);
    return ((FindFn)(*(void***)cm)[kVtFind])(cm, name, false);
}

static void ResolveAuto(CVar& c)
{
    if (_wcsicmp(c.value, L"auto") != 0) return;
    int v = -1;
    if (!_wcsicmp(c.name, L"r.Streaming.PoolSize")) v = g_tier->pool;
    else if (!_wcsicmp(c.name, L"r.Streaming.MaxTempMemoryAllowed")) v = g_tier->temp;
    else if (!_wcsicmp(c.name, L"r.RenderTargetPoolMin")) v = g_tier->rtpool;
    else if (!_wcsicmp(c.name, L"r.Shadow.WholeSceneShadowCacheMb")) v = g_tier->shadow;
    else if (!_wcsicmp(c.name, L"r.SkinCache.SceneMemoryLimitInMB")) v = g_tier->skin;
    else if (!_wcsicmp(c.name, L"r.VT.PoolSizeScale")) v = g_vramMB >= 10000 ? 2 : 1;
    else if (!_wcsicmp(c.name, L"D3D12.ResidencyManagement")) { if (g_vramMB >= 12000) v = 0; else { c.skip = true; return; } }
    if (v < 0) { Log("cvars: %ls=auto has no automatic value, skipped", c.name); c.skip = true; return; }
    swprintf(c.value, 64, L"%d", v);
}

static void LoadCVars()
{
    static wchar_t sec[32768];
    DWORD n = GetPrivateProfileSectionW(L"Cvars", sec, 32768, g_ini);
    for (wchar_t* p = sec; p < sec + n && *p; p += wcslen(p) + 1) {
        if (*p == L';' || *p == L'#') continue;
        wchar_t* eq = wcschr(p, L'=');
        if (!eq || g_ncvars >= 256) continue;
        CVar& c = g_cvars[g_ncvars];
        size_t nl = eq - p; while (nl && (p[nl - 1] == L' ' || p[nl - 1] == L'\t')) --nl;
        wchar_t* v = eq + 1; while (*v == L' ' || *v == L'\t') ++v;
        if (!nl || nl >= 96 || wcslen(v) >= 64) continue;
        wcsncpy(c.name, p, nl); c.name[nl] = 0;
        wcscpy(c.value, v);
        for (size_t k = wcslen(c.value); k && (c.value[k - 1] == L' ' || c.value[k - 1] == L'\t' || c.value[k - 1] == L'\r'); --k) c.value[k - 1] = 0;
        ResolveAuto(c);
        ++g_ncvars;
    }
    if (IniInt(L"Visual", L"ReflexoMelhor", 0)) {   // 1.15.25: sharper screen-space reflections (water), his visual choice
        static const wchar_t* add[][2] = { { L"r.SSR.Quality", L"4" }, { L"r.SSR.MaxRoughness", L"0.8" },
                                           { L"r.SSR.HalfResSceneColor", L"0" }, { L"r.Water.SingleLayer.SSRTAA", L"1" } };
        for (auto& a : add) {
            int i = 0; while (i < g_ncvars && _wcsicmp(g_cvars[i].name, a[0])) ++i;
            if (i == g_ncvars) { if (g_ncvars >= 256) continue; ++g_ncvars; }
            CVar& c = g_cvars[i]; wcscpy(c.name, a[0]); wcscpy(c.value, a[1]); c.done = c.skip = false;
        }
        Log("visual: better reflections on (r.SSR.Quality=4, r.SSR.MaxRoughness=0.8, r.SSR.HalfResSceneColor=0, r.Water.SingleLayer.SSRTAA=1)");
    }
    g_cvarsLeft = 0;
    for (int i = 0; i < g_ncvars; ++i) if (!g_cvars[i].skip) ++g_cvarsLeft;
    Log("cvars: %d settings in [Cvars] (%d to apply)", g_ncvars, g_cvarsLeft);
}

// Applies what can be applied now. Returns the number still missing.
static int ApplyCVars(const char* who)
{
    void* cm = ConsoleManager();
    if (!cm) return g_cvarsLeft;
    EnterCriticalSection(&g_cvarCs);
    int applied = 0;
    for (int i = 0; i < g_ncvars; ++i) {
        CVar& c = g_cvars[i];
        if (c.done || c.skip) continue;
        void* var = FindCVar(cm, c.name);
        if (!var) continue;
        void** vt = *(void***)var;
        if (!InImage(vt) || !InText(vt[kVtSet])) { c.skip = true; --g_cvarsLeft; Log("cvars: %ls has an unexpected layout, skipped", c.name); continue; }
        typedef void (*SetFn)(void*, const wchar_t*, uint32_t);
        ((SetFn)vt[kVtSet])(var, c.value, ECVF_SetByCode);
        c.done = true; --g_cvarsLeft; ++applied;
        Log("cvars: %ls=%ls (%s)", c.name, c.value, who);
    }
    int left = g_cvarsLeft;
    LeaveCriticalSection(&g_cvarCs);
    (void)applied;
    return left;
}

static void LogMissingCVars()
{
    for (int i = 0; i < g_ncvars; ++i)
        if (!g_cvars[i].done && !g_cvars[i].skip) Log("cvars: %ls not found in this game (ignored)", g_cvars[i].name);
}

// ---------------------------------------------------------------- memory: async VirtualFree
typedef BOOL(WINAPI* VirtualFree_t)(LPVOID, SIZE_T, DWORD);
static VirtualFree_t o_VirtualFree;
static SIZE_T g_freeMin = 1 << 20;
static CRITICAL_SECTION g_freeCs;
static HANDLE g_freeEvt;
static void* g_freeQ[4096]; static int g_freeHead, g_freeTail;
static volatile LONG64 g_freeBytesPending, g_freeCount, g_freeBytes;

static BOOL WINAPI Hk_VirtualFree(LPVOID addr, SIZE_T size, DWORD type)
{
    if (type == MEM_RELEASE && size == 0 && addr) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.AllocationBase == addr && mbi.RegionSize >= g_freeMin &&
            g_freeBytesPending < (LONG64)2048 << 20) {
            EnterCriticalSection(&g_freeCs);
            int next = (g_freeTail + 1) & 4095;
            bool ok = next != g_freeHead;
            if (ok) { g_freeQ[g_freeTail] = addr; g_freeTail = next; InterlockedAdd64(&g_freeBytesPending, (LONG64)mbi.RegionSize); }
            LeaveCriticalSection(&g_freeCs);
            if (ok) { SetEvent(g_freeEvt); return TRUE; }
        }
    }
    return o_VirtualFree(addr, size, type);
}

static DWORD WINAPI FreeThread(LPVOID)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        WaitForSingleObject(g_freeEvt, INFINITE);
        for (;;) {
            void* a = nullptr;
            EnterCriticalSection(&g_freeCs);
            if (g_freeHead != g_freeTail) { a = g_freeQ[g_freeHead]; g_freeHead = (g_freeHead + 1) & 4095; }
            LeaveCriticalSection(&g_freeCs);
            if (!a) break;
            MEMORY_BASIC_INFORMATION mbi; SIZE_T sz = 0;
            if (VirtualQuery(a, &mbi, sizeof mbi)) sz = mbi.RegionSize;
            o_VirtualFree(a, 0, MEM_RELEASE);
            InterlockedAdd64(&g_freeBytesPending, -(LONG64)sz);
            InterlockedIncrement64(&g_freeCount); InterlockedAdd64(&g_freeBytes, (LONG64)sz);
        }
    }
}

// ---------------------------------------------------------------- frame monitor + game-thread work (PeekMessageW)
typedef BOOL(WINAPI* PeekMessageW_t)(LPMSG, HWND, UINT, UINT, UINT);
static PeekMessageW_t o_PeekMessageW;
static bool g_monitor; static double g_hitchMs = 40; static double g_summarySec = 60; static int g_maxHitchLines = 300;
static LONGLONG g_lastCall, g_frameStart; static double g_nextSummary, g_nextCvarTry;
static uint32_t g_hist[256]; static uint64_t g_frames; static double g_sumMs; static uint32_t g_hitches, g_hitchLines, g_hitchesTotal;
static bool g_gtPrioDone;

static double g_gtStallMs = 25;
static volatile bool g_tickHooked;
static void PushSpike(LONGLONG beg, LONGLONG end, double ms, double median, char kind);
static double g_medianMs = 7.0;
static bool g_dispOn;
static void ReflApply(); static void ShadowApply();
static void DisplayCacheReset(const char* why);
static BOOL WINAPI Hk_PeekMessageW(LPMSG msg, HWND wnd, UINT a, UINT b, UINT rm)
{
    if (GetCurrentThreadId() == g_mainTid) {
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        double now = double(t.QuadPart - g_qpc0.QuadPart) / double(g_qpf.QuadPart);
        if (!g_gameThreadPumping) {
            InterlockedExchange(&g_gameThreadPumping, 1);
            g_frameStart = t.QuadPart; g_nextSummary = now + g_summarySec; g_nextCvarTry = now;
            Log("game thread: message pump started");
        }
        // the game thread pumps window messages at least once per frame (and while it waits for the render thread):
        // a long gap between two pumps means the game thread itself was stuck
        if (g_lastCall) {
            double gap = double(t.QuadPart - g_lastCall) * 1000.0 / double(g_qpf.QuadPart);
            if (g_monitor && !g_tickHooked && gap >= g_gtStallMs && gap < 3000) PushSpike(g_lastCall, t.QuadPart, gap, g_medianMs, 'G');
        }
        if (g_cvarsLeft > 0 && now >= g_nextCvarTry && now < 180) {   // cvars registered late: retry on the game thread
            ApplyCVars("game thread");
            g_nextCvarTry = now + 2.0;
        }
        ReflApply(); ShadowApply();
        g_lastCall = t.QuadPart;
    }
    BOOL r = o_PeekMessageW(msg, wnd, a, b, rm);
    if (r && msg && g_dispOn) {
        UINT m = msg->message;
        if (m == WM_DISPLAYCHANGE || m == WM_DEVICECHANGE || m == WM_DPICHANGED || (m == WM_SETTINGCHANGE && msg->wParam == SPI_SETWORKAREA))
            DisplayCacheReset(m == WM_DISPLAYCHANGE ? "display mode changed" : m == WM_DEVICECHANGE ? "devices changed" : "screen settings changed");
    }
    return r;
}

static void CubeReport(); static void BarReport();
static void CubeParkWork(double until);
static volatile LONG g_tcArmed;
#include "profiler.inc"
#include "pace.inc"
static uint8_t* volatile g_tcAlt; static bool EnsureFlushHook();
#include "cushion.inc"
#include "tcap.inc"
#include "display.inc"
#include "loads.inc"
#include "preload.inc"
#include "gputrace.inc"
#include "cube.inc"
#include "occl.inc"
#include "navprobe.inc"
#include "meshgate.inc"
#include "lightahead.inc"
#include "earlyarea.inc"
#include "deepreserve.inc"
#include "rtpipe.inc"
#include "refltest.inc"
#include "shadowtest.inc"
#include "gpuclock.inc"
#include "engineini.inc"
#include "popin.inc"

// ---------------------------------------------------------------- CPU
static int PrioValue(int lvl) { return lvl >= 2 ? THREAD_PRIORITY_HIGHEST : lvl == 1 ? THREAD_PRIORITY_ABOVE_NORMAL : THREAD_PRIORITY_NORMAL; }

static void PowerThrottlingOff()
{
    struct PPTS { ULONG Version, ControlMask, StateMask; } s = { 1, 0x1 | 0x4, 0 };  // EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION, off
    auto fn = (BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
    if (fn && fn(GetCurrentProcess(), 4 /*ProcessPowerThrottling*/, &s, sizeof s)) Log("cpu: power throttling (EcoQoS) off for the game");
    else Log("cpu: power throttling setting not available (error %lu)", GetLastError());
}

struct NamedThreadRule { const wchar_t* prefix; int level; bool done; };
static void ThreadPriorities(NamedThreadRule* rules, int nrules, int gameLvl)
{
    typedef HRESULT(WINAPI* GTD)(HANDLE, PWSTR*);
    static GTD getDesc = (GTD)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "GetThreadDescription");
    if (gameLvl > 0 && !g_gtPrioDone) {
        HANDLE h = OpenThread(THREAD_SET_LIMITED_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION, FALSE, g_mainTid);
        if (h) { if (SetThreadPriority(h, PrioValue(gameLvl))) { Log("cpu: GameThread %lu priority %d", g_mainTid, PrioValue(gameLvl)); g_gtPrioDone = true; } CloseHandle(h); }
    }
    if (!getDesc) return;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te; te.dwSize = sizeof te;
    DWORD pid = GetCurrentProcessId();
    DWORD rt = 0, rhi = 0; int rtNum = -1;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE h = OpenThread(THREAD_SET_LIMITED_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        PWSTR d = nullptr;
        if (SUCCEEDED(getDesc(h, &d)) && d) {
            // threads the profiler watches (UE may recreate the render thread: keep the highest number)
            if (!wcsncmp(d, L"RenderThread", 12)) {
                int num = _wtoi(d + 12);
                if (num >= rtNum) { rtNum = num; rt = te.th32ThreadID; }
            } else if (!wcsncmp(d, L"RHIThread", 9)) rhi = te.th32ThreadID;
            for (int i = 0; i < nrules; ++i) {
                if (rules[i].level <= 0 || wcsncmp(d, rules[i].prefix, wcslen(rules[i].prefix)) != 0) continue;
                int want = PrioValue(rules[i].level);
                if (GetThreadPriority(h) < want && SetThreadPriority(h, want)) Log("cpu: %ls (%lu) priority %d", d, te.th32ThreadID, want);
            }
            LocalFree(d);
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    if (rt && rt != g_rtTid) { g_rtTid = rt; Log("threads: RenderThread %lu", rt); }
    if (rhi && rhi != g_rhiTid) { g_rhiTid = rhi; Log("threads: RHIThread %lu", rhi); }
}

static void WorkingSetFloor()
{
    MEMORYSTATUSEX ms; ms.dwLength = sizeof ms;
    if (!GlobalMemoryStatusEx(&ms)) return;
    int pct = IniInt(L"Memoria", L"WorkingSetFloorPct", 25), maxMB = IniInt(L"Memoria", L"WorkingSetFloorMaxMB", 8192);
    SIZE_T minWs = (SIZE_T)(ms.ullTotalPhys / 100 * pct);
    if (minWs > ((SIZE_T)maxMB << 20)) minWs = (SIZE_T)maxMB << 20;
    SIZE_T maxWs = (SIZE_T)ms.ullTotalPhys;
    if (SetProcessWorkingSetSizeEx(GetCurrentProcess(), minWs, maxWs, QUOTA_LIMITS_HARDWS_MIN_DISABLE | QUOTA_LIMITS_HARDWS_MAX_DISABLE))
        Log("memory: working set floor %llu MB (RAM %llu MB)", (unsigned long long)(minWs >> 20), (unsigned long long)(ms.ullTotalPhys >> 20));
    else Log("memory: working set floor not set (error %lu)", GetLastError());
}

// ---------------------------------------------------------------- worker
static DWORD WINAPI MainThread(LPVOID)
{
    bool cvOn = IniInt(L"Motor", L"Enable", 1) != 0;
    if (cvOn) {
        DetectVram();
        LoadCVars();
        if (LocateConsoleManager()) {
            // Early pass: the engine registers its settings during startup, before it reads its ini files.
            // Applying them now (priority "code") means ini files, device profiles and quality presets cannot undo them.
            double t0 = NowSec(), lastProgress = t0; bool first = true; int prevLeft = g_cvarsLeft;
            while (g_cvarsLeft > 0 && !g_gameThreadPumping && NowSec() - t0 < 120) {
                if (ConsoleManager()) {
                    if (first) { Log("cvars: engine settings available"); first = false; lastProgress = NowSec(); }
                    if (ApplyCVars("startup") != prevLeft) { prevLeft = g_cvarsLeft; lastProgress = NowSec(); }
                }
                // fast while the engine is registering its settings, slower once nothing new shows up
                Sleep(NowSec() - lastProgress < 0.5 ? 2 : 20);
            }
            Log("cvars: startup pass done, %d left for the game thread", g_cvarsLeft);
        } else cvOn = false;
    }

    if (IniInt(L"CPU", L"PowerThrottlingOff", 1)) PowerThrottlingOff();
    int pp = IniInt(L"CPU", L"ProcessPriority", 0);
    if (pp > 0) { SetPriorityClass(GetCurrentProcess(), pp >= 2 ? HIGH_PRIORITY_CLASS : ABOVE_NORMAL_PRIORITY_CLASS); Log("cpu: process priority %s", pp >= 2 ? "high" : "above normal"); }
    NamedThreadRule rules[] = {
        { L"RenderThread", IniInt(L"CPU", L"RenderThreadPriority", 1), false },
        { L"RHIThread", IniInt(L"CPU", L"RHIThreadPriority", 1), false },
        { L"FAsyncLoadingThread", IniInt(L"CPU", L"LoadingThreadPriority", 1), false },
        { L"AsyncLoadingThread", IniInt(L"CPU", L"LoadingThreadPriority", 1), false },
    };
    int gameLvl = IniInt(L"CPU", L"GameThreadPriority", 1);

    bool wsDone = IniInt(L"Memoria", L"WorkingSetFloor", 1) == 0;
    double start = NowSec(); bool missingLogged = false, rhiLogged = false;
    for (;;) {
        double t = NowSec() - start;
        ThreadPriorities(rules, 4, gameLvl);
        if (!wsDone && t > 5) { WorkingSetFloor(); wsDone = true; }
        if (!rhiLogged && t > 30) {
            rhiLogged = true;
            Log("rhi: d3d12 core %s, d3d11 %s, ray tracing modules %s",
                GetModuleHandleW(L"D3D12Core.dll") ? "loaded" : "not loaded", GetModuleHandleW(L"d3d11.dll") ? "loaded" : "not loaded",
                GetModuleHandleW(L"nvngx_dlss.dll") ? "(DLSS loaded)" : "");
        }
        if (cvOn && !missingLogged && t > 185) { missingLogged = true; LogMissingCVars(); }
        Sleep(t < 120 ? 2000 : 10000);
    }
}

// ---------------------------------------------------------------- loading: async loading thread
// The engine loads packages on the game thread unless "s.AsyncLoadingThreadEnabled" is set in its ini or
// -AsyncLoadingThread is on the command line. It reads the command line with GetCommandLineW at startup.
static int g_wantAlt, g_wantApi, g_apiRemoved, g_noRhiThread;
static bool StrStrIW_(const wchar_t* h, const wchar_t* n)
{
    size_t ln = wcslen(n);
    for (; *h; ++h) if (!_wcsnicmp(h, n, ln) && (h[ln] == 0 || h[ln] == L' ' || h[ln] == L'"')) return true;
    return false;
}
typedef LPWSTR(WINAPI* GetCommandLineW_t)();
static GetCommandLineW_t o_GetCommandLineW;
static LPWSTR WINAPI Hk_GetCommandLineW()
{
    static wchar_t* cached;
    if (!cached) {
        LPWSTR org = o_GetCommandLineW();
        size_t n = wcslen(org);
        bool has = wcsstr(org, L"AsyncLoadingThread") != nullptr;   // the user's own choice wins (-NoAsyncLoadingThread too)
        wchar_t* buf = (wchar_t*)HeapAlloc(GetProcessHeap(), 0, (n + 96) * sizeof(wchar_t));
        if (!buf) return org;
        wcscpy(buf, org);
        if (!has && g_wantAlt) wcscat(buf, L" -AsyncLoadingThread");
        if (g_noRhiThread && !StrStrIW_(org, L"-rhithread") && !StrStrIW_(org, L"-norhithread")) wcscat(buf, L" -norhithread");
        if (g_wantApi) {   // the ini's [Motor] DirectX wins: take out any other API switch from the launch options
            static const wchar_t* sw[] = { L"-dx11", L"-dx12", L"-d3d11", L"-d3d12", L"-vulkan" };
            int removed = 0;
            for (const wchar_t* sws : sw) {
                size_t ls = wcslen(sws);
                for (wchar_t* q = buf; *q; ) {
                    if ((q == buf || q[-1] == L' ' || q[-1] == L'"') && !_wcsnicmp(q, sws, ls) && (q[ls] == 0 || q[ls] == L' ' || q[ls] == L'"')) {
                        memmove(q, q + ls, (wcslen(q + ls) + 1) * sizeof(wchar_t)); ++removed;
                    } else ++q;
                }
            }
            g_apiRemoved = removed;
            wcscat(buf, g_wantApi == 11 ? L" -dx11" : L" -dx12");
        }
        cached = buf;
    }
    return cached;
}

// ---------------------------------------------------------------- entry
static void Init()
{
    QueryPerformanceFrequency(&g_qpf); QueryPerformanceCounter(&g_qpc0);
    g_mainTid = GetCurrentThreadId();
    {   // the game thread is the process' first thread (ASI loaders normally run on it, but make sure)
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            THREADENTRY32 te; te.dwSize = sizeof te; ULONGLONG best = ~0ull; DWORD pid = GetCurrentProcessId();
            for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
                if (te.th32OwnerProcessID != pid) continue;
                HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
                if (!h) continue;
                FILETIME c, e, k, u;
                if (GetThreadTimes(h, &c, &e, &k, &u)) {
                    ULONGLONG ct = ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime;
                    if (ct < best) { best = ct; g_mainTid = te.th32ThreadID; }
                }
                CloseHandle(h);
            }
            CloseHandle(snap);
        }
    }
    g_base = (uint8_t*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    g_imageSize = nt->OptionalHeader.SizeOfImage;
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if (!memcmp(sec[i].Name, ".text", 5)) { g_textBeg = g_base + sec[i].VirtualAddress; g_textEnd = g_textBeg + sec[i].Misc.VirtualSize; }
    if (!g_textBeg) { g_textBeg = g_base; g_textEnd = g_base + g_imageSize; }

    GetModuleFileNameW(g_self, g_dir, MAX_PATH);
    wchar_t* slash = wcsrchr(g_dir, L'\\'); if (slash) slash[1] = 0;
    swprintf(g_ini, MAX_PATH, L"%lsFISTStutterFix.ini", g_dir);
    if (GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES) {
        HANDLE f = CreateFileW(g_ini, GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, g_defaultIni, (DWORD)g_defaultIniSize, &w, nullptr); CloseHandle(f); }
    }

    InitializeCriticalSection(&g_logCs);
    InitializeCriticalSection(&g_cvarCs);
    InitializeCriticalSection(&g_freeCs);
    wchar_t logp[MAX_PATH], prevp[MAX_PATH];
    swprintf(logp, MAX_PATH, L"%lsFISTStutterFix.log", g_dir);
    swprintf(prevp, MAX_PATH, L"%lsFISTStutterFix.prev.log", g_dir);
    MoveFileExW(logp, prevp, MOVEFILE_REPLACE_EXISTING);
    g_log = CreateFileW(logp, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    SYSTEMTIME st; GetLocalTime(&st);
    Log("FISTStutterFix " FIX_VERSION " loaded %04d-%02d-%02d %02d:%02d:%02d, game timestamp 0x%08X%s", st.wYear, st.wMonth, st.wDay, st.wHour,
        st.wMinute, st.wSecond, nt->FileHeader.TimeDateStamp, nt->FileHeader.TimeDateStamp == 0x63648FAE ? " (Steam 1.200.002)" : "");
    Log("game thread id %lu, loader thread id %lu", g_mainTid, GetCurrentThreadId());

    g_monitor = IniInt(L"Monitor", L"Enable", 1) != 0;
    g_hitchMs = IniInt(L"Monitor", L"HitchMs", 40);
    g_summarySec = IniInt(L"Monitor", L"SummarySec", 60); if (g_summarySec < 5) g_summarySec = 5;
    g_maxHitchLines = IniInt(L"Monitor", L"MaxHitchLines", 300);
    g_spikeMinMs = IniInt(L"Monitor", L"SpikeMinMs", 15);
    g_spikeFactor = IniInt(L"Monitor", L"SpikeFactorPct", 250) / 100.0;
    g_gtStallMs = IniInt(L"Monitor", L"GameThreadStallMs", 25);
    g_profOn = IniInt(L"Profiler", L"Enable", 1) != 0;
    g_profIntervalMs = IniInt(L"Profiler", L"IntervalMs", 4); if (g_profIntervalMs < 1) g_profIntervalMs = 1;
    g_maxReports = IniInt(L"Profiler", L"MaxReports", 300);
    InitializeCriticalSection(&g_spikeCs);
    InitializeCriticalSection(&g_frameCs);
    g_dispOn = IniInt(L"CPU", L"DisplayInfoCache", 1) != 0;
    MH_Initialize();
    {
        HANDLE th2 = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
            if (g_dispOn) InstallDisplayCache();
            g_preloadOn = IniInt(L"Carregamento", L"PreloadEnemies", 1);
            if (g_monitor || g_preloadOn || IniInt(L"Carregamento", L"PreAquecer", 1)) HookStaticLoadObject();
            g_warmOn = IniInt(L"Carregamento", L"PreAquecer", 1);
            if (g_warmOn) {
                int minV = IniInt(L"Carregamento", L"PreAquecerMinVramMB", 10000);
                for (int i = 0; i < 30 && !g_vramMB; ++i) Sleep(100);   // VRAM is detected by the other worker
                g_warmBudgetMs = IniInt(L"Carregamento", L"PreAquecerMsPorQuadro", 0);
                g_warmPreMenuMs = IniInt(L"Carregamento", L"PreAquecerMaxAntesDoMenuMs", 0);
                int minR = IniInt(L"Carregamento", L"PreAquecerMinRamMB", 15000);
                MEMORYSTATUSEX ms = { sizeof ms }; GlobalMemoryStatusEx(&ms);
                int ramMB = (int)(ms.ullTotalPhys >> 20);
                // level: auto = full with 30 GB+ RAM and 16 GB+ VRAM, basic with the minimums below, else off
                wchar_t lv[32] = {}; GetPrivateProfileStringW(L"Carregamento", L"PreAquecerNivel", L"auto", lv, 32, g_ini);
                int full = IniInt(L"Carregamento", L"PreAquecerCompletoMinRamMB", 30000), fullV = IniInt(L"Carregamento", L"PreAquecerCompletoMinVramMB", 15000);
                if (!_wcsicmp(lv, L"basico")) g_warmLevel = 1; else if (!_wcsicmp(lv, L"completo")) g_warmLevel = 2;
                else g_warmLevel = (ramMB >= full && (!g_vramMB || g_vramMB >= fullV)) ? 2 : 1;
                if (g_vramMB && g_vramMB < minV) { g_warmOn = 0; Log("warm: off, %d MB VRAM < %d MB ([Carregamento] PreAquecerMinVramMB)", g_vramMB, minV); }
                else if (ramMB < minR) { g_warmOn = 0; Log("warm: off, %d MB RAM < %d MB ([Carregamento] PreAquecerMinRamMB)", ramMB, minR); }
                else { Log("warm: PC has %d MB RAM, %d MB VRAM -> %s pre-warm", ramMB, g_vramMB, g_warmLevel >= 2 ? "full" : "basic"); WarmLoadList(); }
            }
            if (g_preloadOn || g_warmOn) HookLoadMap();
            g_barWant = IniInt(L"Render", L"AgruparBarreiras", 1) != 0;
            if (IniInt(L"Profiler", L"GpuCounters", 1) || g_barWant) {
                HANDLE tg = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                    for (int i = 0; i < 1200 && !GetModuleHandleW(L"D3D12Core.dll"); ++i) Sleep(100);   // wait for the game's own D3D12
                    if (GetModuleHandleW(L"D3D12Core.dll")) { Sleep(2000); InstallGpuTrace(); }
                    else Log("gpu: D3D12 not used by the game, GPU counters off");
                    return 0;
                }, nullptr, 0, nullptr);
                if (tg) CloseHandle(tg);
            }
            if (IniInt(L"Carregamento", L"PreAquecerEmLote", 0) && EnsureFlushHook()) Log("warm: batch mode ready (requests queued together, one flush per batch)");
            InstallTCap();
            if (g_monitor || g_cuHooked || g_tcOn || g_paceFps > 0 || g_paceAuto || IniInt(L"Ritmo", L"FpsFixo", IniInt(L"TraversalCap", L"FpsFixo", 0)) > 0) HookEngineTick();
            Log("profiler: %s (every %d ms, GameThread / RenderThread / RHIThread, only reported for spikes)", g_profOn ? "on" : "off", g_profIntervalMs);
            return ProfilerThread(nullptr);
        }, nullptr, 0, nullptr);
        if (th2) CloseHandle(th2);
    }

    WriteEngineIni();
    InstallPace();
    InstallCushion();
    InstallCubeFix();
    InstallOcclusionFrames();
    InstallNavProbe();
    InstallMeshGate(); InstallLightAhead(); InstallEarlyArea();
    InstallDeepReserve();
    InstallFlushDelay();
    InstallRtSwitch(); InstallReflTest(); InstallShadowTest();
    InstallGpuClock();
    if (PatchIat("USER32.dll", "PeekMessageW", (void*)Hk_PeekMessageW, (void**)&o_PeekMessageW)) Log("hook: game thread frame hook on");
    g_wantAlt = IniInt(L"Carregamento", L"AsyncLoadingThread", 1);
    g_wantApi = IniInt(L"Motor", L"DirectX", 0); if (g_wantApi != 11 && g_wantApi != 12) g_wantApi = 0;
    g_noRhiThread = IniInt(L"Motor", L"SemThreadRHI", 0);
    if (g_wantAlt || g_wantApi || g_noRhiThread) {
        if (PatchIat("KERNEL32.dll", "GetCommandLineW", (void*)Hk_GetCommandLineW, (void**)&o_GetCommandLineW)) {
            if (g_noRhiThread) Log("rhi: RHI thread off (-norhithread): the render thread sends the GPU work itself, so texture uploads no longer wait for the RHI thread");
            if (g_wantAlt) Log("loading: async loading thread requested (-AsyncLoadingThread): packages are read and deserialized off the game thread");
            if (g_wantApi) { o_GetCommandLineW ? (void)Hk_GetCommandLineW() : (void)0; Log("rhi: DirectX %d forced on the command line (-dx%d)%s", g_wantApi, g_wantApi, g_apiRemoved ? ", the other API switch in the launch options was taken out" : ""); }
        }
    }
    if (IniInt(L"Memoria", L"FreeAsync", 1)) {
        g_freeMin = (SIZE_T)IniInt(L"Memoria", L"FreeAsyncMinKB", 1024) << 10;
        g_freeEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE th = CreateThread(nullptr, 0, FreeThread, nullptr, 0, nullptr);
        if (th) {
            CloseHandle(th);
            if (PatchIat("KERNEL32.dll", "VirtualFree", (void*)Hk_VirtualFree, (void**)&o_VirtualFree))
                Log("memory: async release of blocks >= %llu KB on", (unsigned long long)(g_freeMin >> 10));
        }
    }
    HANDLE th = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    if (th) CloseHandle(th);
}

extern "C" BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const wchar_t* n = wcsrchr(exe, L'\\'); n = n ? n + 1 : exe;
        if (_wcsicmp(n, L"ZingangGame-Win64-Shipping.exe") != 0) return TRUE;   // only inside the game
        Init();
    }
    return TRUE;
}
