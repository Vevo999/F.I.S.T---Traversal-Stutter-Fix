#pragma once
// Frame cushion, pure logic (no Windows calls, so it can be tested outside the game).
// Two sides: the RHI thread asks when each finished frame may go to the screen, the game thread asks how much
// game time the next frame advances. Times are in seconds.
#include <atomic>
#include <algorithm>
#include <cmath>

struct CushionCore {
    double P = 1.0 / 120;          // steady interval between two frames on the screen
    bool elastic = true;           // open the interval a little while a stall is under way, so it is shared by several frames
    double next = 0;               // slot of the next frame (0 = start a new grid)
    std::atomic<long long> debtUs{0};      // screen time the game clock has not advanced yet
    std::atomic<long long> eatUs{0}, eatAtUs{-10000000};   // already given to the game in one piece (pause, load)
    // adaptive step down
    int lateRing[240] = {}, li = 0, ln = 0;

    void Reset(double fps) { P = 1.0 / fps; next = 0; debtUs = 0; eatUs = 0; eatAtUs = -10000000; li = ln = 0; }

    // RHI thread: when may this frame be shown?
    double Slot(double now) const { return next > now ? next : now; }
    // RHI thread: a stall is under way and this frame is held dt longer on purpose. It counts as screen time the game
    // clock still owes, but not as a missed slot
    void Stretch(double dt) { if (next == 0) return; next += dt; debtUs += (long long)(dt * 1e6); }
    // RHI thread: the frame goes out at 'now'. Returns how late it is for its slot (0 = on time)
    double Shown(double now)
    {
        double late = next == 0 ? 0 : now - next;
        next = now + P;                        // no catch-up: the frames after a stall keep the steady interval
        if (late < 0) late = 0;
        double owe = late;
        double eat = eatUs.load() * 1e-6;
        if (eat > 0) {
            if (now - eatAtUs.load() * 1e-6 < 0.3) { double e = std::min(eat, owe); owe -= e; eatUs -= (long long)(e * 1e6); }
            else eatUs = 0;
        }
        debtUs += (long long)(std::min(owe, 0.25) * 1e6);
        lateRing[li] = late > P / 8; li = (li + 1) % 240; if (ln < 240) ++ln;
        return late;
    }
    // RHI thread: 10% of the last 240 frames missed their slot -> this PC can't hold the interval here
    bool TooFast()
    {
        if (ln < 240) return false;
        int n = 0; for (int v : lateRing) n += v;
        return n >= 24;
    }
    // RHI thread, free fps mode: the interval glides to the wanted one (no step in the frametime line)
    void Glide(double wantP)
    {
        if (P < wantP) P = std::min(wantP, P * 1.08);
        else if (P > wantP) P = std::max(wantP, P * 0.99);
    }
    void SetFps(double fps) { P = 1.0 / fps; li = ln = 0; }

    // game thread: game time of the next frame. real = measured length of the last game frame
    double GameStep(double real, double now)
    {
        if (real > 0.1) {                      // pause, load, alt-tab: the engine handles it as before
            eatUs = (long long)((real - P) * 1e6); eatAtUs = (long long)(now * 1e6); debtUs = 0;
            return real;
        }
        double debt = debtUs.load() * 1e-6;
        double cap = 0.10 * P + std::max(0.0, debt - 0.03) * 0.5;
        double c = std::min(debt * 0.15, cap);
        debtUs -= (long long)(c * 1e6);
        return P + c;
    }
};
