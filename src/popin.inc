// ---------------------------------------------------------------- [Render] TexturasPorQuadro, PaginasPorQuadro (1.21.7)
// Textures that sharpen late. This fix lets 4 textures per frame go to the graphics card (r.Streaming.MaxNumTexturesToStreamPerFrame;
// the engine alone has no limit), so that a new area does not send hundreds at once. The queue of a big area then takes seconds
// although most frames have time to spare. Here the small number only holds while an area is crossed or a frame has just been
// late; ~0.2 s later the larger one applies. The same for the pages of virtual textures (r.VT.MaxUploadsPerFrame, engine: 8).
// The final image is the same, it is complete sooner.
struct PopinState {
    int calm = 0; bool fast = false; double avg = 0;
    bool Step(double ms, bool crossing)                    // true = change over now
    {
        bool late = avg > 0 && ms > avg * 1.6;
        avg = avg == 0 ? ms : avg * 0.95 + std::min(ms, avg * 2) * 0.05;
        calm = crossing || late ? 0 : calm + 1;
        bool want = calm >= 30;
        if (want == fast) return false;
        fast = want; return true;
    }
};
static void PopinFrame(double ms)                          // game thread, once per frame
{
    static int on = -1, tex, pages; static PopinState st; static void* cTex; static void* cVt; static LONG changes; static double next;
    if (on < 0) { tex = IniInt(L"Render", L"TexturasPorQuadro", 0); pages = IniInt(L"Render", L"PaginasPorQuadro", 0); on = tex > 0 || pages > 0; }
    if (!on || !g_tcArmed || !g_cmSlot || !*g_cmSlot) return;
    static int oldTex, oldPages;
    if (on == 1) {
        on = 2;
        auto open = [](const wchar_t* name, int& old) -> void* {
            void* c = FindCVar(*g_cmSlot, name); int* v = c ? ((int* (*)(void*))(*(void***)c)[0x58 / 8])(c) : nullptr;
            if (!v || *v <= 0) { Log("textures: %ls left as it is", name); return nullptr; }
            old = *v; return c;
        };
        if (tex > 0) cTex = open(L"r.Streaming.MaxNumTexturesToStreamPerFrame", oldTex);
        if (pages > 0) cVt = open(L"r.VT.MaxUploadsPerFrame", oldPages);
        if (cTex && tex <= oldTex) cTex = nullptr;
        if (cVt && pages <= oldPages) cVt = nullptr;
        if (!cTex && !cVt) { on = 0; return; }
        Log("textures: up to %d textures and %d pages per frame while nothing loads, %d and %d in crossings", cTex ? tex : oldTex, cVt ? pages : oldPages, oldTex, oldPages);
    }
    if (st.Step(ms, g_gateFull != 0)) {
        ++changes; wchar_t b[16];
        auto set = [&](void* c, int v) { if (c) { swprintf(b, 16, L"%d", v); ((void (*)(void*, const wchar_t*, uint32_t))(*(void***)c)[kVtSet])(c, b, ECVF_SetByCode); } };
        set(cTex, st.fast ? tex : oldTex); set(cVt, st.fast ? pages : oldPages);
    }
    double now = NowSec(); if (now >= next) { if (next > 0) Log("textures: %ld changes of the limit in the last minute, now %s", changes, st.fast ? "the larger one" : "the one for crossings"); changes = 0; next = now + 60; }
}
