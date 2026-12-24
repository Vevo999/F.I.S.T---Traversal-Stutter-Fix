// ---------------------------------------------------------------- [Visual] TesteSombra (1.23.1, test only, off by default)
// A character shadow with straight edges, as if cut by a box. F9 changes, while playing, who draws the shadows, to compare the same
// scene. As many beeps as the number: 1 = as this fix sets it, 2 = everything of this fix that touches ray tracing or animation and
// can change while playing goes back to the game's own way, 3 = no ray traced shadows, 4 = no shadows made per object,
// 5 = no capsule shadows and no preshadows.
static volatile LONG g_shWant; static int g_shNow;
static void ShadowApply()                                  // game thread, every message pump
{
    int m = g_shWant; if (m == g_shNow || !m) return;
    struct Var { const wchar_t* name; int mode, value, fix; bool read; };   // mode: where it takes 'value'; fix: value in the others
    static Var v[] = { { L"r.RayTracing.NonBlockingPipelineCreation", 2, 0, 1 }, { L"r.RayTracing.CacheShaderRecords", 2, 0, 1 }, { L"r.RayTracing.ParallelMeshBatchSetup", 2, 0, 1 },
        { L"r.RayTracing.DebugForceBuildMode", 2, 0, 1 }, { L"a.ForceParallelAnimUpdate", 2, 0, 1 },
        { L"r.RayTracing.Shadows", 3, 0, 0, true }, { L"r.Shadow.PerObject", 4, 0, 0, true }, { L"r.CapsuleShadows", 5, 0, 0, true }, { L"r.Shadow.Preshadows", 5, 0, 0, true } };
    static bool first = true; static bool ok[sizeof v / sizeof *v]; void* cm = ConsoleManager(); if (!cm) return;
    for (size_t i = 0; first && i < sizeof v / sizeof *v; ++i) {
        void* c = FindCVar(cm, v[i].name); int* p = c ? ((int* (*)(void*))(*(void***)c)[0x58 / 8])(c) : nullptr;
        ok[i] = c && (!v[i].read || p); if (v[i].read && p) v[i].fix = *p;
        Log("shadows: %ls = %d%s", v[i].name, p ? *p : v[i].fix, !ok[i] ? " (cannot be changed)" : p ? "" : " (value not read)");
    }
    first = false; g_shNow = m;
    InterlockedExchange(&g_rtBypass, m == 2);
    for (size_t i = 0; i < sizeof v / sizeof *v; ++i) if (ok[i]) { wchar_t b[16]; swprintf(b, 16, L"%d", v[i].mode == m ? v[i].value : v[i].fix); ReflSet(v[i].name, b); }
    static const char* const what[] = { "", "as the fix sets it", "the game's own way", "no ray traced shadows", "no per object shadows", "no capsule shadows, no preshadows" };
    Log("shadows: mode %d, %s", m, what[m]);
}
static DWORD WINAPI ShadowKeyThread(LPVOID)
{
    int mode = 1; bool down = false;
    for (;; Sleep(20)) {
        bool d = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (d && !down) {
            DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid == GetCurrentProcessId()) {
                mode = mode % 5 + 1; InterlockedExchange(&g_shWant, mode);
                for (int i = 0; i < mode; ++i) { Beep(1000, 90); Sleep(90); }
            }
        }
        down = d;
    }
}
static void InstallShadowTest()
{
    if (!IniInt(L"Visual", L"TesteSombra", 0)) return;
    if (HANDLE h = CreateThread(nullptr, 0, ShadowKeyThread, nullptr, 0, nullptr)) { CloseHandle(h); Log("shadows: test on, F9 changes the mode (1 to 5 beeps)"); }
}
