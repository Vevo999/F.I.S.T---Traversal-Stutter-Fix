// ---------------------------------------------------------------- [Motor] NavegacaoAssincrona (1.15.23)
// When an area streams in, the AI navmesh tiles around it are rebuilt and the collision geometry for them was
// gathered ON the game thread (PhysX exports, 20-35 ms spikes at area changes). ARecastNavMesh has a config flag,
// bDoFullyAsyncNavDataGathering, that gathers it inside the background build tasks instead. Config properties are
// read from the user Engine.ini before the maps load, so the DLL writes that one key there, between its own marker
// lines, at every start (and removes the block when the option is 0). Same navmesh, built off the game thread.
static void WriteEngineIni()
{
    int on = IniInt(L"Motor", L"NavegacaoAssincrona", 0);
    wchar_t dir[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if (!n || n >= MAX_PATH - 80) return;
    std::wstring d = dir; d += L"\\ZingangGame\\Saved\\Config\\WindowsNoEditor";
    std::wstring path = d + L"\\Engine.ini";
    std::string text;
    { FILE* f = _wfopen(path.c_str(), L"rb"); if (f) { char b[65536]; size_t r; while ((r = fread(b, 1, sizeof b, f)) > 0) text.append(b, r); fclose(f); } }
    const std::string B = "; FISTStutterFix begin", E = "; FISTStutterFix end";
    size_t p = text.find(B);
    if (p != std::string::npos) { size_t q = text.find(E, p); if (q != std::string::npos) { q += E.size(); while (q < text.size() && (text[q] == '\r' || text[q] == '\n')) ++q; text.erase(p, q - p); } }
    bool already = text.find("bDoFullyAsyncNavDataGathering=True") != std::string::npos;   // the game may save the key back without our markers
    if (on && !already) {
        if (!text.empty() && text.back() != '\n') text += "\r\n";
        text += B + "\r\n[/Script/NavigationSystem.RecastNavMesh]\r\nbDoFullyAsyncNavDataGathering=True\r\n" + E + "\r\n";
    }
    if (on && already && p == std::string::npos) { Log("engine.ini: async navmesh data gathering already set"); return; }
    if (on || p != std::string::npos) {
        for (size_t i = 3; i <= d.size(); ++i) if (i == d.size() || d[i] == L'\\') CreateDirectoryW(d.substr(0, i).c_str(), nullptr);   // no shell32 inside DllMain
        FILE* f = _wfopen(path.c_str(), L"wb");
        if (f) { fwrite(text.data(), 1, text.size(), f); fclose(f); Log("engine.ini: async navmesh data gathering %s", on ? "on" : "removed"); }
        else Log("engine.ini: could not write %ls", path.c_str());
    }
}
