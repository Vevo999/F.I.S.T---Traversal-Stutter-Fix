// ---------------------------------------------------------------- [Profiler] TempoGpu (1.20.0)
// How long the GPU really takes: a fence is signalled after each submission of the RHI thread and a helper thread notes
// when it completes (0.5 ms steps). Nothing is added to the game's command lists. Frames where the GPU was busy much
// longer than usual are logged with what they carried, so a late GPU can be told from a waiting CPU.
struct GtSub { UINT64 v; LONGLONG cpu; LONG frame; LONG blas, tex, mb10, rays; };
static GtSub g_gtRing[1024]; static volatile LONG64 g_gtHead;         // written by the RHI thread only
static ID3D12Fence* g_gtFence; static void* g_gtQueue; static bool g_gtWant; static int g_gtFail;

static DWORD WINAPI GtThread(LPVOID)
{
    HANDLE tm = CreateWaitableTimerExW(nullptr, nullptr, 2 /*high resolution*/, TIMER_ALL_ACCESS);
    if (!tm) tm = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    double f = 1000.0 / (double)g_qpf.QuadPart;
    LONG64 tail = 0; LONGLONG lastDone = 0; LONG frame = -1; double busy = 0, big = 0, med = 0; LONG c[4] = {}; int bigBlas = 0;
    double sum = 0, worst = 0; int frames = 0, slow = 0, logs = 0; double next = NowSec() + 60;
    double blasMs = 0; LONG64 blasN = 0;
    // one frame in 64 is followed without sleeping, so its GPU time is exact; the others carry up to 0.5 ms of delay
    // for each submission and only serve to find the long ones
    double exSum = 0; int exN = 0; bool exWhole = false;
    for (;;) {
        LONG64 hd = g_gtHead; LONG cur = hd ? g_gtRing[(hd - 1) & 1023].frame : 0;
        LARGE_INTEGER nw; QueryPerformanceCounter(&nw);
        if (g_cuActive && hd && (cur & 63) < 3 && double(nw.QuadPart - g_gtRing[(hd - 1) & 1023].cpu) * f < 30) { if ((cur & 63) == 0) exWhole = true; YieldProcessor(); }
        else { exWhole = false; LARGE_INTEGER due; due.QuadPart = -5000; SetWaitableTimer(tm, &due, 0, nullptr, nullptr, FALSE); WaitForSingleObject(tm, 5); }
        UINT64 done = g_gtFence->GetCompletedValue();
        if (done == ~0ull) return 0;                                 // device lost
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        LONG64 head = g_gtHead; MemoryBarrier();
        if (head - tail > 1000) { tail = head; lastDone = t.QuadPart; frame = -1; continue; }
        LONG64 first = tail; while (tail < head && g_gtRing[tail & 1023].v <= done) ++tail;
        if (tail == first) continue;
        // all submissions that completed in this step share its time
        LONGLONG from = g_gtRing[first & 1023].cpu; if (lastDone > from) from = lastDone;
        double ms = double(t.QuadPart - from) * f / double(tail - first); if (ms < 0) ms = 0;
        lastDone = t.QuadPart;
        for (LONG64 i = first; i < tail; ++i) {
            GtSub& s = g_gtRing[i & 1023];
            if (s.frame != frame) {
                if (frame >= 0 && g_cuActive) {
                    ++frames; sum += busy; if (busy > worst) worst = busy;
                    if ((frame & 63) == 1 && exWhole && busy < 9) { exSum += busy; ++exN; }
                    med = med ? med + (busy > med ? 0.02 : -0.02) : busy;
                    if (busy > 9 && busy > med * 1.7) {
                        ++slow;
                        if (logs++ < 300) Log("gpu time: a frame kept the GPU busy %.1f ms (usual %.1f), longest piece %.1f ms (with %d BLAS builds); in the frame: %ld BLAS builds, %ld texture copies, %.1f MB copied, %ld ray dispatches",
                            busy, med, big, bigBlas, (long)c[0], (long)c[1], c[2] / 10.0, (long)c[3]);
                    }
                    if (c[0] >= 20 && med) { blasMs += busy > med ? busy - med : 0; blasN += c[0]; }
                }
                frame = s.frame; busy = big = 0; bigBlas = 0; memset(c, 0, sizeof c);
            }
            busy += ms; if (ms > big) { big = ms; bigBlas = s.blas; }
            c[0] += s.blas; c[1] += s.tex; c[2] += s.mb10; c[3] += s.rays;
        }
        if (NowSec() >= next) {
            next = NowSec() + 60;
            if (frames) Log("gpu time: last minute %d frames, GPU busy %.2f ms per frame on average, worst %.1f, %d slow; frames with 20+ BLAS builds: %lld builds cost %.1f ms more than usual in all", frames, sum / frames, worst, slow, (long long)blasN, blasMs);
            if (exN) Log("gpu time: exact GPU time of %d ordinary frames %.2f ms on average; BLAS builds so far: %ld fast, %ld normal", exN, exSum / exN, (long)g_blasFast, (long)g_blasSlow);
            exSum = 0; exN = 0;
            frames = slow = 0; sum = worst = blasMs = 0; blasN = 0;
        }
    }
}

// RHI thread, right after each submission
static void GtSubmit(void* q)
{
    if (!g_gtWant || g_gtFail || !g_cuActive) return;
    auto qu = (ID3D12CommandQueue*)q;
    if (!g_gtFence) {
        // GetDesc (slot 18) by hand: struct returns differ between compilers
        D3D12_COMMAND_QUEUE_DESC qd = {}; ((void* (STDMETHODCALLTYPE*)(void*, void*))(*(void***)q)[18])(q, &qd);
        if (qd.Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
        ID3D12Device* d = nullptr;
        if (FAILED(qu->GetDevice(__uuidof(ID3D12Device), (void**)&d)) || !d) { g_gtFail = 1; return; }
        HRESULT hr = d->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g_gtFence); d->Release();
        HANDLE th = SUCCEEDED(hr) && g_gtFence ? CreateThread(nullptr, 0, GtThread, nullptr, 0, nullptr) : nullptr;
        if (!th) { g_gtFail = 1; Log("gpu time: not available"); return; }
        CloseHandle(th); g_gtQueue = q; Log("gpu time: on, measured from outside (one fence per submission)");
    }
    if (q != g_gtQueue) return;
    static LONG64 pb, pt, pm, pr; LONG64 b = g_gpuC[G_BLAS], x = g_gpuC[G_COPYTEX], m = g_gpuC[G_COPYBYTES], r = g_gpuC[G_RAYS];
    LONG64 h = g_gtHead; LARGE_INTEGER t; QueryPerformanceCounter(&t);
    GtSub& s = g_gtRing[h & 1023];
    s.v = (UINT64)h + 1; s.cpu = t.QuadPart; s.frame = g_gateShown;
    s.blas = (LONG)(b - pb); s.tex = (LONG)(x - pt); s.mb10 = (LONG)((m - pm) * 10 / 1048576); s.rays = (LONG)(r - pr);
    pb = b; pt = x; pm = m; pr = r;
    if (FAILED(qu->Signal(g_gtFence, s.v))) { g_gtFail = 1; return; }
    MemoryBarrier(); g_gtHead = h + 1;
}
