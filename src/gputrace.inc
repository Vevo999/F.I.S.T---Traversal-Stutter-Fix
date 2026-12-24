// ---------------------------------------------------------------- GPU work counters (D3D12)
// What the GPU is given in each frame, counted where the game records it (ID3D12GraphicsCommandList / queue
// calls inside D3D12Core): draws, compute, ray tracing builds and rays, copies (streaming uploads), clears.
// On a spike frame the log shows those numbers next to a normal frame, so the GPU spike can be pinned to a cause.
enum GpuC { G_DRAW, G_TRIS, G_DISPATCH, G_GROUPS, G_INDIRECT, G_RAYS, G_RAYPIX, G_BLAS, G_BLASTRI, G_BLASUPD, G_TLAS, G_TLASINST,
            G_COPYBUF, G_COPYBYTES, G_COPYTEX, G_COPYRES, G_BARRIER, G_CLEAR, G_PSO, G_SUBMIT, G_NEWTEX, G_NEWBUF, G_N };
static const char* kGpuName[G_N] = { "draws", "Mtris", "dispatch", "kgroups", "indirect", "dispatchRays", "Mrays", "BLAS builds", "BLAS Mtris",
    "BLAS updates", "TLAS builds", "TLAS instances", "buffer copies", "MB copied", "texture copies", "resource copies", "barriers", "clears", "PSO sets", "submits", "textures created", "buffers created" };
static volatile LONG64 g_gpuC[G_N];
static LONG64 g_gpuPrev[G_N];
static double g_gpuAvg[G_N];
static LONG64 g_gpuRing[4][G_N]; static int g_gpuRingPos;
static bool g_gpuOn;

#define GADD(i, v) InterlockedExchangeAdd64(&g_gpuC[i], (LONG64)(v))
typedef void (STDMETHODCALLTYPE* DrawI_t)(void*, UINT, UINT, UINT, UINT);
typedef void (STDMETHODCALLTYPE* DrawII_t)(void*, UINT, UINT, UINT, INT, UINT);
typedef void (STDMETHODCALLTYPE* Disp_t)(void*, UINT, UINT, UINT);
typedef void (STDMETHODCALLTYPE* CopyBuf_t)(void*, void*, UINT64, void*, UINT64, UINT64);
typedef void (STDMETHODCALLTYPE* CopyTex_t)(void*, const void*, UINT, UINT, UINT, const void*, const void*);
typedef void (STDMETHODCALLTYPE* CopyRes_t)(void*, void*, void*);
typedef void (STDMETHODCALLTYPE* Barrier_t)(void*, UINT, const void*);
typedef void (STDMETHODCALLTYPE* ClearRtv_t)(void*, D3D12_CPU_DESCRIPTOR_HANDLE, const FLOAT*, UINT, const D3D12_RECT*);
typedef void (STDMETHODCALLTYPE* ExecInd_t)(void*, void*, UINT, void*, UINT64, void*, UINT64);
typedef void (STDMETHODCALLTYPE* SetPso_t)(void*, void*);
typedef void (STDMETHODCALLTYPE* BuildAS_t)(void*, const void*, UINT, const void*);
typedef void (STDMETHODCALLTYPE* Rays_t)(void*, const void*);
typedef void (STDMETHODCALLTYPE* Exec_t)(void*, UINT, void* const*);
static DrawI_t o_DrawI; static DrawII_t o_DrawII; static Disp_t o_Disp; static CopyBuf_t o_CopyBuf; static CopyTex_t o_CopyTex;
static CopyRes_t o_CopyRes; static Barrier_t o_Barrier; static ClearRtv_t o_ClearRtv; static ExecInd_t o_ExecInd; static SetPso_t o_SetPso, o_SetPso1;
typedef HRESULT (STDMETHODCALLTYPE* CreateCommitted_t)(void*, const void*, UINT, const D3D12_RESOURCE_DESC*, UINT, const void*, REFIID, void**);
typedef HRESULT (STDMETHODCALLTYPE* CreatePlaced_t)(void*, void*, UINT64, const D3D12_RESOURCE_DESC*, UINT, const void*, REFIID, void**);
static CreateCommitted_t o_CreateCommitted; static CreatePlaced_t o_CreatePlaced;
static HRESULT STDMETHODCALLTYPE Hk_CreateCommitted(void* d, const void* hp, UINT hf, const D3D12_RESOURCE_DESC* rd, UINT st, const void* cv, REFIID iid, void** out)
{ if (rd) GADD(rd->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? G_NEWBUF : G_NEWTEX, 1); return o_CreateCommitted(d, hp, hf, rd, st, cv, iid, out); }
static HRESULT STDMETHODCALLTYPE Hk_CreatePlaced(void* d, void* h, UINT64 ofs, const D3D12_RESOURCE_DESC* rd, UINT st, const void* cv, REFIID iid, void** out)
{ if (rd) GADD(rd->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? G_NEWBUF : G_NEWTEX, 1); return o_CreatePlaced(d, h, ofs, rd, st, cv, iid, out); }
static BuildAS_t o_BuildAS; static Rays_t o_Rays; static Exec_t o_Exec;


// ---------------------------------------------------------------- [Render] AgruparBarreiras (1.15.20)
// When content streams in, the RHI records thousands of small texture copies, each with its own
// ResourceBarrier call before and after (24-42k barriers in 4 frames on spikes). Transition barriers recorded
// right after a copy are held and sent together with the next ones in ONE call, just before the next GPU work
// on that command list. A copy whose source or destination is in the held list, any non-copy work, Close and
// Reset send the held barriers first, so every barrier still lands before the work that needs it. Only plain
// transitions (no UAV / aliasing barriers) are held. Fewer driver calls, same GPU result.
struct BarList { void* cl; int n; bool afterCopy; D3D12_RESOURCE_BARRIER b[64]; };
static bool g_barWant;
static BarList g_bar[32]; static SRWLOCK g_barLock = SRWLOCK_INIT; static volatile LONG g_barUsed; static bool g_barOn;
static LONG64 g_barHeld, g_barCalls, g_barCallsSaved;
static BarList* BarFind(void* c) { for (auto& e : g_bar) if (e.cl == c) return &e; return nullptr; }
static void BarFlush(void* c)
{
    if (!g_barUsed) return;
    D3D12_RESOURCE_BARRIER tmp[64]; int n = 0;
    AcquireSRWLockExclusive(&g_barLock);
    BarList* e = BarFind(c);
    if (e) { n = e->n; if (n) memcpy(tmp, e->b, n * sizeof tmp[0]); e->cl = nullptr; e->n = 0; e->afterCopy = false; InterlockedDecrement(&g_barUsed); }
    ReleaseSRWLockExclusive(&g_barLock);
    if (n) { ++g_barCalls; o_Barrier(c, (UINT)n, tmp); }
}
// a copy: send what is held if it touches one of the copy's resources, then mark the list as "in a copy run"
static void BarCopy(void* c, void* r1, void* r2)
{
    if (!g_barOn) return;
    bool touch = false;
    AcquireSRWLockExclusive(&g_barLock);
    BarList* e = g_barUsed ? BarFind(c) : nullptr;
    if (e) for (int i = 0; i < e->n && !touch; ++i) { void* r = e->b[i].Transition.pResource; touch = r == r1 || r == r2; }
    ReleaseSRWLockExclusive(&g_barLock);
    if (touch) BarFlush(c);
    AcquireSRWLockExclusive(&g_barLock);
    e = g_barUsed ? BarFind(c) : nullptr;
    if (!e) for (auto& x : g_bar) if (!x.cl) { e = &x; e->cl = c; e->n = 0; InterlockedIncrement(&g_barUsed); break; }
    if (e) e->afterCopy = true;
    ReleaseSRWLockExclusive(&g_barLock);
}
// returns true if the barriers were held
static bool BarHold(void* c, UINT n, const D3D12_RESOURCE_BARRIER* b)
{
    if (!g_barOn || !g_barUsed || !b || n == 0 || n > 32) return false;
    for (UINT i = 0; i < n; ++i) if (b[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !b[i].Transition.pResource || b[i].Flags != D3D12_RESOURCE_BARRIER_FLAG_NONE) return false;
    bool held = false, dup = false;
    AcquireSRWLockExclusive(&g_barLock);
    BarList* e = BarFind(c);
    if (e && e->afterCopy && e->n + (int)n <= 64) {
        for (UINT i = 0; i < n && !dup; ++i) for (int k = 0; k < e->n && !dup; ++k) dup = e->b[k].Transition.pResource == b[i].Transition.pResource;
        if (!dup) { memcpy(e->b + e->n, b, n * sizeof *b); if (e->n) ++g_barCallsSaved; e->n += n; held = true; g_barHeld += n; }
    }
    ReleaseSRWLockExclusive(&g_barLock);
    return held;
}
#define BFL(c) do { if (g_barUsed) BarFlush(c); } while (0)
// generic flush-then-forward hooks for the other work calls (integer/pointer arguments only)
static void* o_Gen[80];
template <int S> static uintptr_t STDMETHODCALLTYPE Hk_Gen(void* c, uintptr_t a, uintptr_t b, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j)
{ BFL(c); return ((uintptr_t(STDMETHODCALLTYPE*)(void*, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))o_Gen[S])(c, a, b, d, e, f, g, h, i, j); }
typedef void (STDMETHODCALLTYPE* ClearDsv_t)(void*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_CLEAR_FLAGS, FLOAT, UINT8, UINT, const D3D12_RECT*);
static ClearDsv_t o_ClearDsv;
static void STDMETHODCALLTYPE Hk_ClearDsv(void* c, D3D12_CPU_DESCRIPTOR_HANDLE h, D3D12_CLEAR_FLAGS f, FLOAT d, UINT8 s, UINT n, const D3D12_RECT* r) { BFL(c); o_ClearDsv(c, h, f, d, s, n, r); }
static void BarReport()
{
    if (!g_barOn) return;
    Log("barriers: %lld held after copies and sent together (%lld driver calls saved, %lld grouped calls)", g_barHeld, g_barCallsSaved, g_barCalls);
}

static void STDMETHODCALLTYPE Hk_DrawI(void* c, UINT v, UINT i, UINT a, UINT b) { BFL(c); GADD(G_DRAW, 1); GADD(G_TRIS, (UINT64)v * i / 3); o_DrawI(c, v, i, a, b); }
static void STDMETHODCALLTYPE Hk_DrawII(void* c, UINT n, UINT i, UINT a, INT b, UINT d) { BFL(c); GADD(G_DRAW, 1); GADD(G_TRIS, (UINT64)n * i / 3); o_DrawII(c, n, i, a, b, d); }
static void STDMETHODCALLTYPE Hk_Disp(void* c, UINT x, UINT y, UINT z) { BFL(c); GADD(G_DISPATCH, 1); GADD(G_GROUPS, (UINT64)x * y * z); o_Disp(c, x, y, z); }
// who records the texture copies: 1 in 32 calls the caller chain is sampled; spike lines show the top chains
struct CopyChain { uintptr_t a[6]; LONG n; LONG kb; };        // kb > 0: buffer copies (their size), 0: texture copies
static CopyChain g_ccTab[24]; static volatile LONG g_ccLock, g_ccTick;
static volatile LONG g_cbTick;
static void SampleCopyCaller(LONG kb = 0)
{
    void* bt[8] = {}; USHORT n = RtlCaptureStackBackTrace(2, 8, bt, nullptr);
    uintptr_t a[6] = {}; int k = 0;
    for (int i = 0; i < n && k < 6; ++i) { uintptr_t p = (uintptr_t)bt[i]; if (p >= (uintptr_t)g_base && p < (uintptr_t)g_base + 0x9000000) a[k++] = p - (uintptr_t)g_base; }
    if (!k) return;
    if (InterlockedExchange(&g_ccLock, 1)) return;
    int free = -1, hit = -1;
    for (int i = 0; i < 24; ++i) { if (!g_ccTab[i].n) { if (free < 0) free = i; continue; } if (!memcmp(g_ccTab[i].a, a, sizeof a) && !g_ccTab[i].kb == !kb) { hit = i; break; } }
    if (hit >= 0) { ++g_ccTab[hit].n; g_ccTab[hit].kb += kb; } else if (free >= 0) { memcpy(g_ccTab[free].a, a, sizeof a); g_ccTab[free].n = 1; g_ccTab[free].kb = kb; }
    InterlockedExchange(&g_ccLock, 0);
}
static void STDMETHODCALLTYPE Hk_CopyBuf(void* c, void* d, UINT64 dofs, void* s, UINT64 sofs, UINT64 n) { BarCopy(c, d, s); GADD(G_COPYBUF, 1); GADD(G_COPYBYTES, n); if ((InterlockedIncrement(&g_cbTick) & 15) == 0) SampleCopyCaller((LONG)(n >> 10) + 1); o_CopyBuf(c, d, dofs, s, sofs, n); }
static void STDMETHODCALLTYPE Hk_CopyTex(void* c, const void* d, UINT x, UINT y, UINT z, const void* s, const void* b)
{ BarCopy(c, d ? *(void* const*)d : nullptr, s ? *(void* const*)s : nullptr); GADD(G_COPYTEX, 1); if ((InterlockedIncrement(&g_ccTick) & 31) == 0) SampleCopyCaller(); o_CopyTex(c, d, x, y, z, s, b); }
static void CopyCallersReport(bool print)
{
    while (InterlockedExchange(&g_ccLock, 1)) YieldProcessor();
    if (print) {
        for (int r = 0; r < 6; ++r) {                                  // 3 for textures, then 3 for buffers
            int best = -1; for (int i = 0; i < 24; ++i) if (g_ccTab[i].n > 0 && (g_ccTab[i].kb > 0) == (r >= 3) && (best < 0 || g_ccTab[i].n > g_ccTab[best].n)) best = i;
            if (best < 0) continue;
            char line[300]; int L;
            if (r < 3) L = snprintf(line, sizeof line, "  texture copies made by (%ld samples):", g_ccTab[best].n * 32);
            else L = snprintf(line, sizeof line, "  buffer copies made by (about %ld copies, %.1f MB):", g_ccTab[best].n * 16, g_ccTab[best].kb * 16 / 1024.0);
            for (int j = 0; j < 6 && g_ccTab[best].a[j]; ++j) L += snprintf(line + L, sizeof line - L, " game+0x%llX", (unsigned long long)g_ccTab[best].a[j]);
            Log("%s", line);
            g_ccTab[best].n = -g_ccTab[best].n;   // printed
        }
    }
    memset(g_ccTab, 0, sizeof g_ccTab);
    InterlockedExchange(&g_ccLock, 0);
}
static void STDMETHODCALLTYPE Hk_CopyRes(void* c, void* d, void* s) { BarCopy(c, d, s); GADD(G_COPYRES, 1); o_CopyRes(c, d, s); }
static void STDMETHODCALLTYPE Hk_Barrier(void* c, UINT n, const void* b) { GADD(G_BARRIER, n); if (BarHold(c, n, (const D3D12_RESOURCE_BARRIER*)b)) return; BFL(c); ++g_barCalls; o_Barrier(c, n, b); }
static void STDMETHODCALLTYPE Hk_ClearRtv(void* c, D3D12_CPU_DESCRIPTOR_HANDLE h, const FLOAT* col, UINT n, const D3D12_RECT* r) { BFL(c); GADD(G_CLEAR, 1); o_ClearRtv(c, h, col, n, r); }
static void STDMETHODCALLTYPE Hk_ExecInd(void* c, void* sig, UINT m, void* a, UINT64 ao, void* cb, UINT64 co) { BFL(c); GADD(G_INDIRECT, 1); o_ExecInd(c, sig, m, a, ao, cb, co); }
static void STDMETHODCALLTYPE Hk_SetPso(void* c, void* p) { GADD(G_PSO, 1); o_SetPso(c, p); }
static void STDMETHODCALLTYPE Hk_SetPso1(void* c, void* p) { GADD(G_PSO, 1); o_SetPso1(c, p); }
static volatile LONG g_blasFast, g_blasSlow;                      // builds asked as "fast build" / anything else
static void STDMETHODCALLTYPE Hk_BuildAS(void* c, const void* desc, UINT n, const void* pb)
{
    BFL(c);
    const uint8_t* d = (const uint8_t*)desc;
    UINT type = *(const UINT*)(d + 8), flags = *(const UINT*)(d + 12), num = *(const UINT*)(d + 16), layout = *(const UINT*)(d + 20);
    if (type == 0) { GADD(G_TLAS, 1); GADD(G_TLASINST, num); }
    else {
        if (flags & 0x20) GADD(G_BLASUPD, 1); else { GADD(G_BLAS, 1); InterlockedIncrement(flags & 8 ? &g_blasFast : &g_blasSlow); }
        UINT64 tris = 0;
        const uint8_t* arr = *(const uint8_t* const*)(d + 24);
        for (UINT i = 0; arr && i < num && i < 4096; ++i) {
            const uint8_t* g = layout == 0 ? arr + (size_t)i * 56 : ((const uint8_t* const*)arr)[i];
            if (!g || *(const UINT*)g != 0) continue;                  // triangles only
            UINT ic = *(const UINT*)(g + 24), vc = *(const UINT*)(g + 28);
            tris += (ic ? ic : vc) / 3;
        }
        GADD(G_BLASTRI, tris);
    }
    o_BuildAS(c, desc, n, pb);
}
static void STDMETHODCALLTYPE Hk_Rays(void* c, const void* desc)
{
    BFL(c);
    const uint8_t* d = (const uint8_t*)desc;
    GADD(G_RAYS, 1); GADD(G_RAYPIX, (UINT64)*(const UINT*)(d + 88) * *(const UINT*)(d + 92) * *(const UINT*)(d + 96));
    o_Rays(c, desc);
}
// 1.15.14: render/GPU stalls. With the frame limiter the game thread has slack, so a render-thread or GPU stall
// does not show as a slow game frame; it shows as a gap between two GPU submissions of the RHI thread.
#include "gputime.inc"
static LONGLONG g_lastRhiSubmit;
static void STDMETHODCALLTYPE Hk_Exec(void* q, UINT n, void* const* l)
{
    GADD(G_SUBMIT, n);
    if (g_rhiTid && GetCurrentThreadId() == g_rhiTid) {
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        if (g_lastRhiSubmit && g_tcArmed && g_monitor) {
            double ms = double(t.QuadPart - g_lastRhiSubmit) * 1000.0 / double(g_qpf.QuadPart);
            double thr = g_medianMs * 2.2; if (thr < 15.0) thr = 15.0; if (g_cuActive) thr = 10.0;   // with the cushion the wait for the slot is regular
            if (ms >= thr && ms < 1000) PushSpike(g_lastRhiSubmit, t.QuadPart, ms, g_medianMs, 'R');
        }
        g_lastRhiSubmit = t.QuadPart;
        o_Exec(q, n, l); GtSubmit(q); return;
    }
    o_Exec(q, n, l);
}

static bool HookSlot(void** vt, int i, void* hk, void** orig)
{
    return MH_CreateHook(vt[i], hk, orig) == MH_OK && MH_EnableHook(vt[i]) == MH_OK;
}

static void InstallGpuTrace()
{
    wchar_t p[MAX_PATH]; GetSystemDirectoryW(p, MAX_PATH); wcscat(p, L"\\d3d12.dll");
    if (!GetModuleHandleW(L"d3d12.dll")) { Log("gpu: game is not on DirectX 12 (yet), GPU counters off"); return; }
    HMODULE m = LoadLibraryW(p);
    auto create = m ? (HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**))GetProcAddress(m, "D3D12CreateDevice") : nullptr;
    ID3D12Device* dev = nullptr;
    if (!create || FAILED(create(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dev)) || !dev) { Log("gpu: no D3D12 device, GPU counters off"); return; }
    ID3D12CommandAllocator* al = nullptr; ID3D12GraphicsCommandList* cl = nullptr; ID3D12CommandQueue* q = nullptr;
    D3D12_COMMAND_QUEUE_DESC qd = {}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&q);
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&al);
    if (al) dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&cl);
    // ID3D12GraphicsCommandList4 {8754318e-d3a9-4541-98cf-645b50dc4874}: has the ray tracing methods
    static const GUID iidL4 = { 0x8754318e, 0xd3a9, 0x4541, { 0x98, 0xcf, 0x64, 0x5b, 0x50, 0xdc, 0x48, 0x74 } };
    void* l4 = nullptr;
    if (cl) cl->QueryInterface(iidL4, &l4);
    int n = 0;
    if (cl) {
        void** vt = *(void***)cl;
        n += HookSlot(vt, 12, (void*)Hk_DrawI, (void**)&o_DrawI);
        n += HookSlot(vt, 13, (void*)Hk_DrawII, (void**)&o_DrawII);
        n += HookSlot(vt, 14, (void*)Hk_Disp, (void**)&o_Disp);
        n += HookSlot(vt, 15, (void*)Hk_CopyBuf, (void**)&o_CopyBuf);
        n += HookSlot(vt, 16, (void*)Hk_CopyTex, (void**)&o_CopyTex);
        n += HookSlot(vt, 17, (void*)Hk_CopyRes, (void**)&o_CopyRes);
        n += HookSlot(vt, 25, (void*)Hk_SetPso, (void**)&o_SetPso);
        n += HookSlot(vt, 26, (void*)Hk_Barrier, (void**)&o_Barrier);
        n += HookSlot(vt, 48, (void*)Hk_ClearRtv, (void**)&o_ClearRtv);
        n += HookSlot(vt, 59, (void*)Hk_ExecInd, (void**)&o_ExecInd);
    }
    if (l4) {
        void** vt = *(void***)l4;
        n += HookSlot(vt, 72, (void*)Hk_BuildAS, (void**)&o_BuildAS);
        n += HookSlot(vt, 75, (void*)Hk_SetPso1, (void**)&o_SetPso1);
        n += HookSlot(vt, 76, (void*)Hk_Rays, (void**)&o_Rays);
        ((IUnknown*)l4)->Release();
    }
    if (q) n += HookSlot(*(void***)q, 10, (void*)Hk_Exec, (void**)&o_Exec);
    if (g_barWant && cl && l4 && o_Barrier && o_CopyTex && o_CopyBuf && o_CopyRes && o_DrawI && o_DrawII && o_Disp && o_ClearRtv && o_ExecInd && o_BuildAS && o_Rays) {
        // every other call that makes the GPU work (or ends the list) sends the held barriers first
        void** vt = *(void***)cl; void** vt4 = *(void***)l4;
        int bad = 0;
        auto gen = [&](void** t, int i, void* hk) { MH_STATUS st = MH_CreateHook(t[i], hk, &o_Gen[i]);
            if (st == MH_ERROR_ALREADY_CREATED) { Log("barriers: slot %d shares code with another hook", i); ++bad; return; }
            if (st != MH_OK || MH_EnableHook(t[i]) != MH_OK) ++bad; };
#define GEN(T, I) gen(T, I, (void*)&Hk_Gen<I>)
        GEN(vt, 9); GEN(vt, 10); GEN(vt, 18); GEN(vt, 19); GEN(vt, 27);
        GEN(vt, 49); GEN(vt, 50); GEN(vt, 51); GEN(vt, 52); GEN(vt, 53); GEN(vt, 54); GEN(vt, 55);
        GEN(vt4, 60); GEN(vt4, 61); GEN(vt4, 64); GEN(vt4, 66); GEN(vt4, 68); GEN(vt4, 69); GEN(vt4, 71); GEN(vt4, 73); GEN(vt4, 74);
#undef GEN
        if (MH_CreateHook(vt[47], (void*)Hk_ClearDsv, (void**)&o_ClearDsv) != MH_OK || MH_EnableHook(vt[47]) != MH_OK) ++bad;
        g_barOn = bad == 0;   // only switched on once every hook is in place
        Log("barriers: grouping after copies %s", g_barOn ? "on" : "OFF (a hook failed, nothing is held)");
    }
    {   // resource creation (ID3D12Device slots 27 CreateCommittedResource, 29 CreatePlacedResource): tells new textures from streamed mips
        void** dvt = *(void***)dev;
        n += HookSlot(dvt, 27, (void*)Hk_CreateCommitted, (void**)&o_CreateCommitted);
        n += HookSlot(dvt, 29, (void*)Hk_CreatePlaced, (void**)&o_CreatePlaced);
    }
    if (cl) { cl->Close(); cl->Release(); }
    if (al) al->Release();
    if (q) q->Release();
    dev->Release();
    g_gpuOn = n > 0 && IniInt(L"Profiler", L"GpuCounters", 1);
    g_gtWant = g_gpuOn && IniInt(L"Profiler", L"TempoGpu", 0);
    Log("gpu: GPU work counters on (%d of 16 D3D12 calls%s)", n, l4 ? "" : ", no ray tracing interface");
}

// called once per game frame from the frame hook
static void GpuFrame(bool spike, double ms, double median)
{
    if (!g_gpuOn) return;
    LONG64 cur[G_N], d[G_N];
    for (int i = 0; i < G_N; ++i) { cur[i] = g_gpuC[i]; d[i] = cur[i] - g_gpuPrev[i]; g_gpuPrev[i] = cur[i]; }
    memcpy(g_gpuRing[g_gpuRingPos & 3], d, sizeof d); ++g_gpuRingPos;
    if ((g_gpuRingPos & 255) == 0 && !spike) CopyCallersReport(false);   // keep only recent callers
    if (spike) {
        // GPU work for this game frame is recorded 1-2 frames later: show this frame and the 3 before it, summed, against 4 normal frames
        LONG64 s[G_N] = {};
        for (int f = 0; f < 4; ++f) for (int i = 0; i < G_N; ++i) s[i] += g_gpuRing[f][i];
        char line[1500]; int L = snprintf(line, sizeof line, "  GPU work, last 4 frames vs 4 normal:");
        for (int i = 0; i < G_N && L < 1400; ++i) {
            double v = (double)s[i], a = g_gpuAvg[i] * 4;
            if (i == G_TRIS || i == G_BLASTRI || i == G_RAYPIX) { v /= 1e6; a /= 1e6; }
            else if (i == G_GROUPS) { v /= 1e3; a /= 1e3; }
            else if (i == G_COPYBYTES) { v /= 1048576.0; a /= 1048576.0; }
            if (v < 0.05 && a < 0.05) continue;
            bool hot = v > a * 1.5 + 0.5;
            L += snprintf(line + L, sizeof line - L, " %s %.1f/%.1f%s", kGpuName[i], v, a, hot ? "(!)" : "");
        }
        Log("%s", line);
        if (s[G_COPYTEX] > g_gpuAvg[G_COPYTEX] * 4 * 3 + 200) CopyCallersReport(true);
    } else if (ms < median * 1.3) {
        for (int i = 0; i < G_N; ++i) g_gpuAvg[i] += ((double)d[i] - g_gpuAvg[i]) * 0.02;
    }
}
