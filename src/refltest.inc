// ---------------------------------------------------------------- [Visual] TesteReflexos (1.21.4, test only, off by default)
// F8 changes, while playing, how the ray traced reflections are drawn, to compare the same scene. As many beeps as the number:
// 1 = as this fix sets it, 2 = as the game does it by itself (a new material is waited for, never drawn black meanwhile),
// 3 = screen space reflections first where they exist (they contain glows and particles), 4 = 1 with transparent objects.
static volatile LONG g_reflWant; static int g_reflNow;
static void ReflSet(const wchar_t* name, const wchar_t* value)
{
    void* cm = ConsoleManager(); void* var = cm ? FindCVar(cm, name) : nullptr; if (!var) { Log("reflections: %ls not found", name); return; }
    void** vt = *(void***)var; if (!InImage(vt) || !InText(vt[kVtSet])) return;
    ((void (*)(void*, const wchar_t*, uint32_t))vt[kVtSet])(var, value, ECVF_SetByCode);
}
static void ReflApply()                                    // game thread, every message pump
{
    int m = g_reflWant; if (m == g_reflNow || !m) return;
    g_reflNow = m;
    InterlockedExchange(&g_rtBypass, m == 2);
    ReflSet(L"r.RayTracing.NonBlockingPipelineCreation", m == 2 ? L"0" : L"1");
    ReflSet(L"r.RayTracing.Reflections.Hybrid", m == 3 ? L"1" : L"0");
    ReflSet(L"r.RayTracing.Reflections.Translucency", m == 4 ? L"1" : L"-1");
    static const char* const what[] = { "", "as the fix sets it", "as the game does it", "screen space first", "with transparent objects" };
    Log("reflections: mode %d, %s", m, what[m]);
}
static DWORD WINAPI ReflKeyThread(LPVOID)
{
    int mode = 1; bool down = false;
    for (;; Sleep(20)) {
        bool d = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        if (d && !down) {
            DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid == GetCurrentProcessId()) {
                mode = mode % 4 + 1; InterlockedExchange(&g_reflWant, mode);
                for (int i = 0; i < mode; ++i) { Beep(1000, 90); Sleep(90); }
            }
        }
        down = d;
    }
}
static void InstallReflTest()
{
    if (!IniInt(L"Visual", L"TesteReflexos", 0)) return;
    if (HANDLE h = CreateThread(nullptr, 0, ReflKeyThread, nullptr, 0, nullptr)) { CloseHandle(h); Log("reflections: test on, F8 changes the mode (1 to 4 beeps)"); }
}
