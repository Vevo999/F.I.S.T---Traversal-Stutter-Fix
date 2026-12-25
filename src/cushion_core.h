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
    int aN = 0, aLate = 0; double aSlack = 0, aRoomSince = -1, aFailFps = 0, aHoldUntil = 0, aHold = 5, aUpAt = -1e9;

    void Reset(double fps) { P = 1.0 / fps; next = 0; debtUs = 0; eatUs = 0; eatAtUs = -10000000; aN = aLate = 0; aSlack = 0; aRoomSince = -1; aFailFps = 0; aHoldUntil = 0; aHold = 5; aUpAt = -1e9; }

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
    // heavy does. A level that failed right after a step up is not tried again for a while (5 s, doubling up to 15 s;
    // it was 10 to 80 s until 1.20.3, which left the fps low for over a minute after a short heavy moment)
    double Adapt(double now, double fps, double lo, double hi, double late, double slack)
    {
        ++aN; aSlack += slack / P; if (late > std::max(0.00015, P / 20)) ++aLate;
        if (aN >= 30 && aLate >= 10) {         // a third of the last frames missed: too fast for this place
            if (now - aUpAt < 5) { aFailFps = fps; aHoldUntil = now + aHold; aHold = std::min(15.0, aHold * 2); }
            aN = aLate = 0; aSlack = 0; aRoomSince = -1;
            return std::max(lo, fps * 0.95);
        }
        if (aN < 60) return fps;
        bool calm = aLate <= 2, room = calm && aSlack / aN > 0.15;
        bool rough = aLate >= 6;               // 10% of 60: the line is uneven
        aN = aLate = 0; aSlack = 0;
        if (rough) {
            if (now - aUpAt < 5) { aFailFps = fps; aHoldUntil = now + aHold; aHold = std::min(15.0, aHold * 2); }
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

// Reserve only where an area is crossed (1.19.0). Outside of that the game thread starts a frame only when at most one
// earlier frame is still on its way to the screen; it waits for an event, nothing is predicted.
// Frames are counted: started (game thread), shown (went to the screen).
struct ReserveGate {
    static constexpr int kFull = 8;        // more than the engine ever works ahead = no limit
    int limit = kFull; double stepAt = 0;

    // game thread, once per frame: how many earlier frames may still be on their way. The reserve is given back one frame at a time
    int Limit(bool crossing, double now)
    {
        if (crossing) { limit = kFull; stepAt = now + 0.1; }
        else if (limit > 1 && now >= stepAt) { limit = limit > 4 ? 3 : limit - 1; stepAt = now + 0.1; }
        return limit;
    }
};

// Less control delay outside of a crossing (1.24.0). A finished frame waits ~3 ms for its slot, and before that the render thread
// waits for the earlier frame to be shown. The game frame, which reads the controls, may start later by as much: here is how long
// after the last shown frame it starts. Only measured, never predicted: the start moves later in small steps while every frame
// is still ready 'margin' before its slot, and goes back at once if one was late. Never more than 0.45 of an interval (0.6 in 1.24.0),
// because a stall that nothing announced finds that much less time to spare.
struct StartHold {
    double margin = 0.0015;
    std::atomic<double> w{0};              // seconds after the last frame on the screen (0 = start as soon as possible)
    double lo1 = 1, lo2 = 1, offUntil = 0, back = 0; int n = 0;   // back = where it was before a crossing or a late frame (1.24.1)
    void Window() { n = 0; lo1 = lo2 = 1; }
    // RHI thread, every frame. slack = how long before its slot it was ready
    void Frame(double slack, double late, bool calm, double now, double P)
    {
        if (!calm) { back = std::max(back, w * 0.8); w = 0; offUntil = now + 0.25; Window(); return; }
        if (late > 0.0003) {                   // a real stall: from the start. A small one: half of it, for a moment
            if (late > 0.002) { back = w * 0.5; w = 0; offUntil = now + 1; } else { back = 0; w = w * 0.5; offUntil = now + 0.5; }
            Window(); return;
        }
        if (now < offUntil) return;
        if (back > 0) {                        // glide back to where it was, as long as there is room
            if (w >= back || slack < margin) back = 0; else { w = std::min(back, w + 0.0001); return; }
        }
        if (slack < margin * 0.5) { w = std::max(0.0, w - 0.0004); Window(); return; }
        if (slack < lo1) { lo2 = lo1; lo1 = slack; } else if (slack < lo2) lo2 = slack;
        if (++n < 32) return;
        double err = lo2 - margin;             // the second smallest of 32
        w = std::min(0.45 * P, std::max(0.0, w + (err > 0 ? std::min(err * 0.3, 0.00025) : std::max(err, -0.0005))));
        Window();
    }
};
