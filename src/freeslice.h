#pragma once
// 1.24.1: released resources are deleted a few per frame. Pure logic (no Windows calls, so it can be tested outside the game).
// The engine keeps them in batches, one per flush, and deletes a whole batch once it is more than 3 flushes old. In a
// crossing one batch holds what 32 frames released: up to 4.5 ms in one go, right after the reserve was used up by the wait
// for the RHI thread, so one late frame every 0.19 s. Here the engine still waits, collects and counts as before, but the
// batches that are old enough are emptied by us right afterwards (the RHI thread is still idle), within a time budget.
#include <cstdint>
struct FreeBatch { void** items; int num, max; uint32_t frame, pad; };
struct FreeSlice {
    FreeBatch** batches; int* count; uint32_t* flushNo;                       // the engine's own list
    double since = 0; long deleted = 0, most = 0; double worst = 0;

    int Held() const { int n = 0; for (int i = 0; i < *count; ++i) n += (*batches)[i].num; return n; }
    // engine(): the engine's flush. del(p): deletes one resource. clock(): seconds. budget in seconds
    template <class Engine, class Delete, class Clock> void Run(double budget, Engine engine, Delete del, Clock clock)
    {
        uint32_t at = *flushNo; int first = -1;
        for (int i = 0; i < *count && (*batches)[i].frame + 3 < at; ++i) if ((*batches)[i].num > 0) { first = i; break; }
        if (first < 0) { since = 0; engine(); return; }
        void** key = (*batches)[first].items; uint32_t was = (*batches)[first].frame;
        (*batches)[first].frame = at;                                         // too young for the engine: it stops here
        engine();
        if (*count < 1 || (*batches)[0].items != key) return;                 // not as expected: the engine deletes it itself, 4 flushes later
        (*batches)[0].frame = was;
        double t0 = clock(); if (since == 0) since = t0;
        if (t0 - since > 3) budget *= 2;                                      // it does not get empty: more at a time
        if (t0 - since > 6) budget *= 2;
        long n = 0;
        for (int i = 0; i < *count && (*batches)[i].frame + 3 < at; ++i)
            while ((*batches)[i].num > 0) {
                FreeBatch& b = (*batches)[i]; void* p = b.items[--b.num];
                del(p); ++n;
                if ((n & 3) == 0 && clock() - t0 > budget) goto done;
            }
        since = 0;
    done:
        deleted += n; if (n > most) most = n; double d = clock() - t0; if (d > worst) worst = d;
    }
};
