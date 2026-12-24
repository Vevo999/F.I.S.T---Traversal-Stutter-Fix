// ---------------------------------------------------------------- [Render] QuadrosDeOclusao (1.20.0)
// To know which objects are hidden, the render thread reads back GPU occlusion results. This build of the game
// takes the number of frames those results may lag from its multi-GPU group count (always 1 with one card) and never
// looks at r.NumBufferedOcclusionQueries, so the render thread must wait for the GPU to finish the PREVIOUS frame,
// every frame. When a new area makes the GPU late, everything stops there and no frame can be prepared ahead.
// The count is inlined in 5 places (issue, read, fence, wait, trim); all 5 have to agree, so either all are changed
// or none. The engine's own arrays hold 3 frames, so 2 and 3 are within what it was built for.
static void InstallOcclusionFrames()
{
    int n = IniInt(L"Render", L"QuadrosDeOclusao", 0);
    if (n < 2) { Log("occlusion: results of the previous frame, as in the game ([Render] QuadrosDeOclusao)"); return; }
    if (n > 3) n = 3;
    // mov reg,3 ... cmovle reg,[groups]  ->  mov reg,n ... nop
    struct Site { uint32_t mov; uint8_t movLen; uint32_t cmov; uint8_t cmovLen; };
    static const Site s[] = { { 0x4E863F0, 5, 0x4E863FB, 7 }, { 0x4E71019, 5, 0x4E7102B, 7 }, { 0x4E802ED, 5, 0x4E80307, 7 },
                              { 0x4EA042D, 5, 0x4EA0449, 7 }, { 0x4E970BE, 6, 0x4E970CF, 8 } };
    static const uint32_t groups = 0x8334984;
    auto nt = (IMAGE_NT_HEADERS64*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    bool ok = nt->FileHeader.TimeDateStamp == 0x63648FAE;
    for (auto& e : s) {
        if (!ok) break;
        const uint8_t* m = g_base + e.mov; const uint8_t* c = g_base + e.cmov;
        int imm; memcpy(&imm, m + e.movLen - 4, 4);
        int rel; memcpy(&rel, c + e.cmovLen - 4, 4);
        const uint8_t* op = c + (e.cmovLen == 8 ? 1 : 0);
        ok = imm == 3 && op[0] == 0x0F && op[1] == 0x4E && (uint32_t)(e.cmov + e.cmovLen + rel) == groups;
    }
    if (!ok) { Log("occlusion: code differs from the analysed build, nothing changed"); return; }
    DWORD old[5]; int un = 0;   // unlock every page first: a half-applied change would be worse than none
    for (; un < 5; ++un) if (!VirtualProtect(g_base + s[un].mov, s[un].cmov + s[un].cmovLen - s[un].mov, PAGE_EXECUTE_READWRITE, &old[un])) break;
    if (un == 5) for (auto& e : s) { memcpy(g_base + e.mov + e.movLen - 4, &n, 4); memset(g_base + e.cmov, 0x90, e.cmovLen); }
    for (int i = un - 1; i >= 0; --i) {
        VirtualProtect(g_base + s[i].mov, s[i].cmov + s[i].cmovLen - s[i].mov, old[i], &old[i]);
        FlushInstructionCache(GetCurrentProcess(), g_base + s[i].mov, s[i].cmov + s[i].cmovLen - s[i].mov);
    }
    if (un == 5) Log("occlusion: the render thread reads results %d frames old, so it no longer waits for the GPU every frame", n);
    else Log("occlusion: could not unlock the code, nothing changed");
}
