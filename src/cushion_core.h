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
    // adaptive fps (1.17.1): follows what the PC holds in the current place, down in ~0.3 s, up again when there is room
    int aN = 0, aLate = 0; double aSlack = 0, aRoomSince = -1, aFailFps = 0, aHoldUntil = 0, aHold = 10, aUpAt = -1e9;

    void Reset(double fps) { P = 1.0 / fps; next = 0; debtUs = 0; eatUs = 0; eatAtUs = -10000000; aN = aLate = 0; aSlack = 0; aRoomSince = -1; aFailFps = 0; aHoldUntil = 0; aHold = 10; aUpAt = -1e9; }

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
        return late;
    }
    // RHI thread, every frame at the wanted interval: how late it was and how long before its slot it was ready.
    // Returns the fps to go for from now on. A single stall (1-3 late frames) does not lower it; a place that is too
    // heavy does. A level that failed right after a step up is not tried again for a while (10 s, doubling up to 80 s)
    double Adapt(double now, double fps, double lo, double hi, double late, double slack)
    {
        ++aN; aSlack += slack / P; if (late > std::max(0.00015, P / 20)) ++aLate;
        if (aN >= 30 && aLate >= 10) {         // a third of the last frames missed: too fast for this place
            if (now - aUpAt < 5) { aFailFps = fps; aHoldUntil = now + aHold; aHold = std::min(80.0, aHold * 2); }
            aN = aLate = 0; aSlack = 0; aRoomSince = -1;
            return std::max(lo, fps * 0.95);
        }
        if (aN < 60) return fps;
        bool calm = aLate <= 2, room = calm && aSlack / aN > 0.15;
        bool rough = aLate >= 6;               // 10% of 60: the line is uneven
        aN = aLate = 0; aSlack = 0;
        if (rough) {
            if (now - aUpAt < 5) { aFailFps = fps; aHoldUntil = now + aHold; aHold = std::min(80.0, aHold * 2); }
            aRoomSince = -1; return std::max(lo, fps * 0.97);
        }
        if (!room || fps >= hi) { aRoomSince = -1; return fps; }
        double up = std::min(hi, fps * 1.03);
        if (aFailFps > 0 && now < aHoldUntil && up >= aFailFps * 0.995) return fps;
        if (aRoomSince < 0) { aRoomSince = now; return fps; }
        if (now - aRoomSince < 1.5) return fps;
        aRoomSince = now; aUpAt = now; return up;
    }
    // RHI thread: the interval glides to the wanted one (no step in the frametime line)
    void Glide(double wantP)
    {
        if (P < wantP) P = std::min(wantP, P * 1.08);
        else if (P > wantP) P = std::max(wantP, P * 0.99);
    }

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

// Low delay (1.18.0): the reserve exists only while it is needed. The rest of the time a game frame starts (and reads the
// controls) as late as it can and still be ready for its slot: slot - time the frame takes from start to finish - margin.
// Frames are numbered: seq = frames started by the game thread, shown = frames that went to the screen.
struct JitCore {
    double est = 0.012;            // time from the start of a game frame to the finished frame, about the 90th percentile
    double margin = 0.001;         // always ready this long before the slot
    double res = 1;                // reserve wanted right now, seconds (large = work as far ahead as the engine allows)
    double start[16] = {}; bool held[16] = {};

    // game thread: earliest start of frame seq. next = slot of frame number 'shown'
    double Target(long seq, long shown, double next, double P) const { return next + (double)(seq - shown) * P - est - res; }
    void Fill() { res = 1; }
    // game thread, once per frame while no reserve is needed: give it back slowly, the screen does not notice
    void Drain(double P)
    {
        if (res > 2 * P) res = 2 * P;
        res = std::max(margin, res - 0.00012);
    }
    // RHI thread: frame 'seq' is finished
    void Arrived(long seq, double now)
    {
        double L = now - start[seq & 15];
        if (L <= 0 || L > 0.2) return;
        if (L < est) est += (L - est) * 0.01;            // also true for a frame that waited behind others
        else if (held[seq & 15] && res < 0.5 * est) est += std::min(L - est, 0.001) * 0.2;
    }
};
