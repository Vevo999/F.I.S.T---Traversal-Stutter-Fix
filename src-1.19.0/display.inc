// ---------------------------------------------------------------- display info cache
// UE rebuilds its display metrics (FDisplayMetrics::RebuildDisplayMetrics) every time some UI / canvas object is made.
// That asks Windows for every display device and reads each monitor's EDID from the registry through SetupAPI:
// 15-150 ms on the game thread, seen in the profiler as a spike at runtime (game+0x47F1280 / 0x47F21E0).
// The answers only change when a monitor or display mode changes, so they are kept and handed back at once;
// WM_DISPLAYCHANGE / WM_DEVICECHANGE / WM_DPICHANGED / WM_SETTINGCHANGE throw the copies away.
#include <map>
#include <string>
#include <vector>
static bool g_dispScoped;
static SRWLOCK g_dispLock = SRWLOCK_INIT;
static volatile LONG g_dispGen;
struct DevKey { std::wstring dev; DWORD idx, flags; bool operator<(const DevKey& o) const { return dev != o.dev ? dev < o.dev : idx != o.idx ? idx < o.idx : flags < o.flags; } };
struct DevVal { BOOL ok; DISPLAY_DEVICEW dd; };
struct ModeVal { BOOL ok; DEVMODEW dm; };
struct EdidVal { bool ok; int32_t w, h, dpi; };
static std::map<DevKey, DevVal>* g_devCache;
static std::map<DevKey, ModeVal>* g_modeCache;
static std::map<std::wstring, EdidVal>* g_edidCache;
static LONG g_dispHits, g_dispMiss;
// the rest is only answered from the copy when UE's monitor code itself asks (return address inside it)
struct MonRec { HMONITOR m; RECT r; };
struct RectKey { LONG l, t, r, b; DWORD f; bool operator<(const RectKey& o) const { return memcmp(this, &o, sizeof *this) < 0; } };
static std::vector<MonRec>* g_monList; static bool g_monListOk;
static std::map<RectKey, HMONITOR>* g_monFromRect; static std::map<RectKey, HMONITOR>* g_monFromPt;
static std::map<int, int>* g_caps; static std::map<std::pair<HMONITOR, int>, std::pair<UINT, UINT>>* g_dpi;
static RECT g_work; static bool g_workOk;
static HDC g_screenDc;
static inline bool InDispScope(void* ra)
{
    uintptr_t r = (uintptr_t)ra - (uintptr_t)g_base;
    return g_dispScoped && ((r >= 0x47F0800 && r < 0x47F2800) || (r >= 0x47FA430 && r < 0x47FA660));
}

static BOOL(WINAPI* o_EnumDisplayDevicesW)(LPCWSTR, DWORD, PDISPLAY_DEVICEW, DWORD);
static BOOL(WINAPI* o_EnumDisplaySettingsW)(LPCWSTR, DWORD, DEVMODEW*);
static bool(*o_GetSizeForDevID)(const void*, int32_t*, int32_t*, int32_t*);

static void DisplayCacheReset(const char* why)
{
    AcquireSRWLockExclusive(&g_dispLock);
    bool had = g_devCache && (!g_devCache->empty() || !g_modeCache->empty() || !g_edidCache->empty());
    if (g_devCache) { g_devCache->clear(); g_modeCache->clear(); g_edidCache->clear(); }
    if (g_monList) { g_monList->clear(); g_monListOk = false; g_monFromRect->clear(); g_monFromPt->clear(); g_caps->clear(); g_dpi->clear(); g_workOk = false; }
    ReleaseSRWLockExclusive(&g_dispLock);
    if (had) Log("display: monitor info cache cleared (%s)", why);
}

static BOOL WINAPI Hk_EnumDisplayDevicesW(LPCWSTR dev, DWORD idx, PDISPLAY_DEVICEW out, DWORD flags)
{
    if (!out || out->cb < offsetof(DISPLAY_DEVICEW, DeviceString) || out->cb > sizeof(DISPLAY_DEVICEW)) return o_EnumDisplayDevicesW(dev, idx, out, flags);
    DevKey k{ dev ? dev : L"", idx, flags };
    DWORD cb = out->cb;
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_devCache->find(k);
    if (it != g_devCache->end()) {
        BOOL ok = it->second.ok;
        if (ok) { memcpy(out, &it->second.dd, cb); out->cb = cb; }
        ReleaseSRWLockShared(&g_dispLock);
        InterlockedIncrement(&g_dispHits);
        return ok;
    }
    ReleaseSRWLockShared(&g_dispLock);
    DevVal v{}; v.dd.cb = sizeof(DISPLAY_DEVICEW);
    v.ok = o_EnumDisplayDevicesW(dev, idx, &v.dd, flags);
    InterlockedIncrement(&g_dispMiss);
    AcquireSRWLockExclusive(&g_dispLock); (*g_devCache)[k] = v; ReleaseSRWLockExclusive(&g_dispLock);
    if (v.ok) { memcpy(out, &v.dd, cb); out->cb = cb; }
    else SetLastError(ERROR_NO_MORE_ITEMS);
    return v.ok;
}

static BOOL WINAPI Hk_EnumDisplaySettingsW(LPCWSTR dev, DWORD mode, DEVMODEW* out)
{
    // only the current / registry mode is asked for again and again; the full mode list goes straight through
    // every mode is kept (the game lists all display modes during level loads: 19 samples in NtUserEnumDisplaySettings)
    // 1.15.9: UE's monitor code (0x47F1799..0x47F17EA) zeroes a 220-byte DEVMODEW and never sets dmSize, so every
    // call went straight to Windows (all display modes listed: 96 ms in the menu, 20 ms in gameplay). Known caller -> full size.
    bool zeroUe = out && out->dmSize == 0 && InDispScope(__builtin_return_address(0));
    if (!out || (!zeroUe && (out->dmSize < offsetof(DEVMODEW, dmFields) || out->dmSize > sizeof(DEVMODEW))))
        return o_EnumDisplaySettingsW(dev, mode, out);
    DevKey k{ dev ? dev : L"", mode, 0 };
    WORD sz = zeroUe ? (WORD)sizeof(DEVMODEW) : out->dmSize, extra = zeroUe ? 0 : out->dmDriverExtra;
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_modeCache->find(k);
    if (it != g_modeCache->end()) {
        BOOL ok = it->second.ok;
        if (ok) { memcpy(out, &it->second.dm, sz); out->dmSize = sz; out->dmDriverExtra = extra; }
        ReleaseSRWLockShared(&g_dispLock);
        InterlockedIncrement(&g_dispHits);
        return ok;
    }
    ReleaseSRWLockShared(&g_dispLock);
    ModeVal v{}; v.dm.dmSize = sizeof(DEVMODEW); v.dm.dmDriverExtra = 0;
    v.ok = o_EnumDisplaySettingsW(dev, mode, &v.dm);
    InterlockedIncrement(&g_dispMiss);
    AcquireSRWLockExclusive(&g_dispLock); (*g_modeCache)[k] = v; ReleaseSRWLockExclusive(&g_dispLock);
    if (v.ok) { memcpy(out, &v.dm, sz); out->dmSize = sz; out->dmDriverExtra = extra; }
    return v.ok;
}

// bool GetSizeForDevID(const FString& DevID, int32& Width, int32& Height, int32& DPI)  (WindowsApplication.cpp, reads EDID)
static bool Hk_GetSizeForDevID(const void* fstr, int32_t* w, int32_t* h, int32_t* dpi)
{
    const wchar_t* s = *(const wchar_t* const*)fstr;
    int n = *(const int32_t*)((const uint8_t*)fstr + 8);
    if (!s || n <= 0 || n > 1024) return o_GetSizeForDevID(fstr, w, h, dpi);
    std::wstring key(s, wcsnlen(s, (size_t)n));
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_edidCache->find(key);
    if (it != g_edidCache->end()) {
        EdidVal v = it->second;
        ReleaseSRWLockShared(&g_dispLock);
        if (v.ok) { *w = v.w; *h = v.h; *dpi = v.dpi; }
        InterlockedIncrement(&g_dispHits);
        return v.ok;
    }
    ReleaseSRWLockShared(&g_dispLock);
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    bool ok = o_GetSizeForDevID(fstr, w, h, dpi);
    QueryPerformanceCounter(&b);
    EdidVal v{ ok, *w, *h, *dpi };
    InterlockedIncrement(&g_dispMiss);
    AcquireSRWLockExclusive(&g_dispLock); (*g_edidCache)[key] = v; ReleaseSRWLockExclusive(&g_dispLock);
    Log("display: monitor size read from EDID in %.1f ms (kept, later reads are instant)", double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_qpf.QuadPart));
    return ok;
}

static BOOL(WINAPI* o_EnumDisplayMonitors)(HDC, LPCRECT, MONITORENUMPROC, LPARAM);
static HMONITOR(WINAPI* o_MonitorFromRect)(LPCRECT, DWORD);
static HMONITOR(WINAPI* o_MonitorFromPoint)(POINT, DWORD);
static HDC(WINAPI* o_GetDC)(HWND);
static int(WINAPI* o_ReleaseDC)(HWND, HDC);
static int(WINAPI* o_GetDeviceCaps)(HDC, int);
static BOOL(WINAPI* o_SystemParametersInfoW)(UINT, UINT, PVOID, UINT);
static HRESULT(WINAPI* o_GetDpiForMonitor)(HMONITOR, int, UINT*, UINT*);

struct MonCollect { std::vector<MonRec>* v; MONITORENUMPROC cb; LPARAM lp; bool stopped; };
static BOOL CALLBACK MonCollectProc(HMONITOR m, HDC dc, LPRECT r, LPARAM lp)
{
    auto c = (MonCollect*)lp;
    c->v->push_back({ m, *r });
    BOOL go = c->cb(m, dc, r, c->lp);
    if (!go) c->stopped = true;
    return go;
}
static BOOL WINAPI Hk_EnumDisplayMonitors(HDC dc, LPCRECT clip, MONITORENUMPROC cb, LPARAM lp)
{
    if (dc || clip || !cb || !InDispScope(__builtin_return_address(0))) return o_EnumDisplayMonitors(dc, clip, cb, lp);
    std::vector<MonRec> copy; bool have = false;
    AcquireSRWLockShared(&g_dispLock);
    if (g_monListOk) { copy = *g_monList; have = true; }
    ReleaseSRWLockShared(&g_dispLock);
    if (have) {
        InterlockedIncrement(&g_dispHits);
        for (auto& m : copy) { RECT r = m.r; if (!cb(m.m, nullptr, &r, lp)) break; }
        return TRUE;
    }
    std::vector<MonRec> got; MonCollect c{ &got, cb, lp, false };
    BOOL ok = o_EnumDisplayMonitors(nullptr, nullptr, MonCollectProc, (LPARAM)&c);
    InterlockedIncrement(&g_dispMiss);
    if (ok && !c.stopped) { AcquireSRWLockExclusive(&g_dispLock); *g_monList = got; g_monListOk = true; ReleaseSRWLockExclusive(&g_dispLock); }
    return ok;
}
static HMONITOR WINAPI Hk_MonitorFromRect(LPCRECT rc, DWORD f)
{
    if (!rc || !InDispScope(__builtin_return_address(0))) return o_MonitorFromRect(rc, f);
    RectKey k{ rc->left, rc->top, rc->right, rc->bottom, f };
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_monFromRect->find(k); HMONITOR m = it != g_monFromRect->end() ? it->second : nullptr;
    ReleaseSRWLockShared(&g_dispLock);
    if (m) { InterlockedIncrement(&g_dispHits); return m; }
    m = o_MonitorFromRect(rc, f);
    if (m) { AcquireSRWLockExclusive(&g_dispLock); (*g_monFromRect)[k] = m; ReleaseSRWLockExclusive(&g_dispLock); }
    return m;
}
static HMONITOR WINAPI Hk_MonitorFromPoint(POINT pt, DWORD f)
{
    if (!InDispScope(__builtin_return_address(0))) return o_MonitorFromPoint(pt, f);
    RectKey k{ pt.x, pt.y, 0, 0, f };
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_monFromPt->find(k); HMONITOR m = it != g_monFromPt->end() ? it->second : nullptr;
    ReleaseSRWLockShared(&g_dispLock);
    if (m) { InterlockedIncrement(&g_dispHits); return m; }
    m = o_MonitorFromPoint(pt, f);
    if (m) { AcquireSRWLockExclusive(&g_dispLock); (*g_monFromPt)[k] = m; ReleaseSRWLockExclusive(&g_dispLock); }
    return m;
}
// UE's monitor code asks for the screen DC only to read its DPI: one screen DC is kept open for it
static HDC WINAPI Hk_GetDC(HWND w)
{
    if (w || !InDispScope(__builtin_return_address(0))) return o_GetDC(w);
    HDC dc = (HDC)InterlockedCompareExchangePointer((PVOID*)&g_screenDc, nullptr, nullptr);
    if (dc) return dc;
    dc = o_GetDC(nullptr);
    if (dc && InterlockedCompareExchangePointer((PVOID*)&g_screenDc, dc, nullptr) != nullptr) { o_ReleaseDC(nullptr, dc); dc = g_screenDc; }
    return dc;
}
static int WINAPI Hk_ReleaseDC(HWND w, HDC dc)
{
    if (!w && dc && dc == g_screenDc) return 1;
    return o_ReleaseDC(w, dc);
}
static int WINAPI Hk_GetDeviceCaps(HDC dc, int idx)
{
    if (!dc || dc != g_screenDc || !InDispScope(__builtin_return_address(0))) return o_GetDeviceCaps(dc, idx);
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_caps->find(idx); bool have = it != g_caps->end(); int v = have ? it->second : 0;
    ReleaseSRWLockShared(&g_dispLock);
    if (have) { InterlockedIncrement(&g_dispHits); return v; }
    v = o_GetDeviceCaps(dc, idx);
    AcquireSRWLockExclusive(&g_dispLock); (*g_caps)[idx] = v; ReleaseSRWLockExclusive(&g_dispLock);
    return v;
}
static BOOL WINAPI Hk_SystemParametersInfoW(UINT act, UINT ui, PVOID pv, UINT wi)
{
    if (act != SPI_GETWORKAREA || !pv || !InDispScope(__builtin_return_address(0))) return o_SystemParametersInfoW(act, ui, pv, wi);
    AcquireSRWLockShared(&g_dispLock);
    bool have = g_workOk; RECT r = g_work;
    ReleaseSRWLockShared(&g_dispLock);
    if (have) { *(RECT*)pv = r; InterlockedIncrement(&g_dispHits); return TRUE; }
    BOOL ok = o_SystemParametersInfoW(act, ui, pv, wi);
    if (ok) { AcquireSRWLockExclusive(&g_dispLock); g_work = *(RECT*)pv; g_workOk = true; ReleaseSRWLockExclusive(&g_dispLock); }
    return ok;
}
static HRESULT WINAPI Hk_GetDpiForMonitor(HMONITOR m, int type, UINT* x, UINT* y)
{
    if (!x || !y || !InDispScope(__builtin_return_address(0))) return o_GetDpiForMonitor(m, type, x, y);
    auto k = std::make_pair(m, type);
    AcquireSRWLockShared(&g_dispLock);
    auto it = g_dpi->find(k); bool have = it != g_dpi->end(); auto v = have ? it->second : std::make_pair(0u, 0u);
    ReleaseSRWLockShared(&g_dispLock);
    if (have) { *x = v.first; *y = v.second; InterlockedIncrement(&g_dispHits); return S_OK; }
    HRESULT hr = o_GetDpiForMonitor(m, type, x, y);
    if (SUCCEEDED(hr)) { AcquireSRWLockExclusive(&g_dispLock); (*g_dpi)[k] = { *x, *y }; ReleaseSRWLockExclusive(&g_dispLock); }
    return hr;
}

static void InstallDisplayCache()
{
    g_devCache = new std::map<DevKey, DevVal>; g_modeCache = new std::map<DevKey, ModeVal>; g_edidCache = new std::map<std::wstring, EdidVal>;
    g_monList = new std::vector<MonRec>; g_monFromRect = new std::map<RectKey, HMONITOR>; g_monFromPt = new std::map<RectKey, HMONITOR>;
    g_caps = new std::map<int, int>; g_dpi = new std::map<std::pair<HMONITOR, int>, std::pair<UINT, UINT>>;
    int n = 0;
    if (PatchIat("USER32.dll", "EnumDisplayDevicesW", (void*)Hk_EnumDisplayDevicesW, (void**)&o_EnumDisplayDevicesW)) ++n;
    if (PatchIat("USER32.dll", "EnumDisplaySettingsW", (void*)Hk_EnumDisplaySettingsW, (void**)&o_EnumDisplaySettingsW)) ++n;
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    static const uint8_t expect[] = { 0x40, 0x55, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x48, 0x8D, 0xAC, 0x24, 0xB0, 0xFA, 0xFF, 0xFF };
    uint8_t* fn = g_base + 0x47F21E0;
    bool edid = false;
    if (nt->FileHeader.TimeDateStamp == 0x63648FAE && memcmp(fn, expect, sizeof expect) == 0)
        edid = MH_CreateHook(fn, (void*)Hk_GetSizeForDevID, (void**)&o_GetSizeForDevID) == MH_OK && MH_EnableHook(fn) == MH_OK;
    int m = 0;
    if (nt->FileHeader.TimeDateStamp == 0x63648FAE) {   // the scoped ones need to know where UE's monitor code is
        g_dispScoped = true;
        if (PatchIat("USER32.dll", "EnumDisplayMonitors", (void*)Hk_EnumDisplayMonitors, (void**)&o_EnumDisplayMonitors)) ++m;
        if (PatchIat("USER32.dll", "MonitorFromRect", (void*)Hk_MonitorFromRect, (void**)&o_MonitorFromRect)) ++m;
        if (PatchIat("USER32.dll", "MonitorFromPoint", (void*)Hk_MonitorFromPoint, (void**)&o_MonitorFromPoint)) ++m;
        if (PatchIat("USER32.dll", "GetDC", (void*)Hk_GetDC, (void**)&o_GetDC)) ++m;
        if (PatchIat("USER32.dll", "ReleaseDC", (void*)Hk_ReleaseDC, (void**)&o_ReleaseDC)) ++m;
        if (PatchIat("GDI32.dll", "GetDeviceCaps", (void*)Hk_GetDeviceCaps, (void**)&o_GetDeviceCaps)) ++m;
        if (PatchIat("USER32.dll", "SystemParametersInfoW", (void*)Hk_SystemParametersInfoW, (void**)&o_SystemParametersInfoW)) ++m;
        HMODULE sh = LoadLibraryW(L"shcore.dll");
        void* gd = sh ? (void*)GetProcAddress(sh, "GetDpiForMonitor") : nullptr;
        if (gd && MH_CreateHook(gd, (void*)Hk_GetDpiForMonitor, (void**)&o_GetDpiForMonitor) == MH_OK && MH_EnableHook(gd) == MH_OK) ++m;
    }
    Log("display: monitor info cache on (%d of 2 Windows calls%s, %d of 8 monitor calls)", n, edid ? ", EDID reads" : ", EDID reads not found in this build", m);
}
