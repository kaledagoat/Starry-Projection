// Build & run (no game needed):
//   clang++ -std=c++23 -DFMT_HEADER_ONLY -Isrc -I<fmt>/include tests/ghost_test.cpp src/Physics.cpp -o ghost_test && ./ghost_test
// Host-side test for StarryProjection's ghost: trains Calibration on a synthetic GD-like cube, then checks
// that the ghost (1) flags an early jump into a spike, (2) picks a later timing that truly survives,
// (3) leaves a well-timed jump alone, (4) refuses to guess for unlearned modes.
#include "Physics.hpp"
#include "Log.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace sp {
    void Log::add(LogLevel, std::string text) { std::printf("  [log] %s\n", text.c_str()); }
}
using namespace sp;

constexpr double DT = 1.0 / 240.0, VX = 311.58, G = 0.958199 * 60.0, JUMP = 11.180032, C = 60.0;
constexpr double FLOOR = 90.0, HALF = 15.0;

struct Truth { double x = 0, y = FLOOR + HALF, v = 0; bool ground = true; };

void step(Truth& t, bool holding) {
    if (holding && t.ground) { t.v = JUMP; t.ground = false; }
    else { t.v = std::max(t.v - G * DT, -15.0); }
    t.x += VX * DT;
    t.y += C * t.v * DT;
    if (t.y - HALF <= FLOOR) { t.y = FLOOR + HALF; t.v = 0; t.ground = true; }
    else t.ground = false;
}

PlayerSnap snap(Truth const& t) {
    PlayerSnap s; s.x = t.x; s.y = t.y; s.v = t.v; s.onGround = t.ground; s.valid = true; return s;
}

int failures = 0;
void expect(bool ok, char const* what) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++failures; }

int main() {
    auto& cal = Calibration::get();
    Truth t; int stepNo = 0;
    PlayerSnap prev = snap(t);
    for (int j = 0; j < 6; ++j) {
        for (int k = 0; k < 120; ++k) {
            ++stepNo;
            StepInput in; in.pressed = (k == 0); in.holding = (k < 5);
            step(t, in.holding);
            auto cur = snap(t);
            cal.observe(prev, cur, DT, in, stepNo);
            prev = cur;
        }
    }
    t.y = 600; t.v = 0; t.ground = false; prev = snap(t);
    for (int k = 0; k < 200; ++k) { ++stepNo; StepInput in; step(t, false); auto cur = snap(t); cal.observe(prev, cur, DT, in, stepNo); prev = cur; }

    auto fall = cal.accel(Mode::Cube, false, false, false, false, 1.f);
    auto j = cal.impulse(Mode::Cube, false, false);
    auto c = cal.yScale(false);
    std::printf("learned: gravity=%.3f (true %.3f) jump=%.4f (true %.4f) C=%.3f\n",
        fall ? *fall : 0.0, -G, j ? *j : 0.0, JUMP, c ? c->c : 0.0);
    expect(fall && std::abs(*fall + G) < 0.01 * G, "gravity learned within 1%");
    expect(j && std::abs(*j - JUMP) < 0.01, "jump impulse learned");
    expect(c && std::abs(c->c - C) < 0.5, "vertical scale learned");

    // A floor spike at x 194..206, 12 units tall.
    std::vector<LiveObject> objs(1);
    objs[0].rect = { 194.f, 90.f, 206.f, 102.f };
    objs[0].centerX = 200.f; objs[0].centerY = 96.f;
    objs[0].kind = ObjKind::Hazard;
    Bounds bounds; bounds.floor = 90.f; bounds.exploredLo = 90.f; bounds.exploredHi = 400.f;

    auto runAt = [&](double startX, int delay, int horizon) {
        PlayerSnap s; s.x = startX; s.y = FLOOR + HALF; s.v = 0; s.onGround = true; s.valid = true;
        Ghost ghost(s, objs, bounds, cal, DT, VX);
        InputPlan plan; plan.pressAt = 1 + delay; plan.releaseAt = plan.pressAt + 5; plan.settleTicks = 12;
        return ghost.run(plan, horizon + delay);
    };
    auto outcome = [](SimResult const& r) {
        return r.outcome == SimOutcome::Survived ? "survives" : r.outcome == SimOutcome::Died ? "DIES" : "unsure";
    };
    // Ground truth with the true model over a long window.
    auto truthAt = [&](double startX, int delay) {
        Truth tt; tt.x = startX;
        for (int s = 1; s <= 200; ++s) {
            bool hold = s >= 1 + delay && s < 1 + delay + 5;
            step(tt, hold);
            double l = tt.x - HALF, r = tt.x + HALF, b = tt.y - HALF, tp = tt.y + HALF;
            if (l < 206 && r > 194 && b < 102 && tp > 90) return false;
        }
        return true;
    };

    std::printf("\nEarly press at x=92, delays 0..12 (lookahead 140t):\n");
    int agree = 0, total = 0;
    for (int d = 0; d <= 12; ++d) {
        auto r = runAt(92.0, d, 140);
        bool truthAlive = truthAt(92.0, d);
        bool ghostAlive = r.outcome == SimOutcome::Survived;
        ++total; if (ghostAlive == truthAlive) ++agree;
        std::printf("  delay %2d: ghost %-8s (tick %3d, landed %3d, clearance %5.1f, %s)  truth %s\n",
            d, outcome(r), r.outcome == SimOutcome::Died ? r.deathStep : r.steps, r.landedAt, r.clearance,
            r.reason.empty() ? "-" : r.reason.c_str(), truthAlive ? "survives" : "DIES");
    }
    expect(agree == total, "ghost matches ground truth for every delay");
    auto early = runAt(92.0, 0, 140);
    expect(early.outcome == SimOutcome::Died && early.launched && early.deathStep > 80, "early press flagged; death is at its landing");

    std::printf("\nSlightly early press at x=104, Balanced (up to 4t, d and d+1 safe, >= 2 units clear):\n");
    int chosen = 0; float bestScore = -1e9f;
    for (int d = 1; d <= 4; ++d) {
        auto a = runAt(104.0, d, 140), b = runAt(104.0, d + 1, 140);
        bool ok = a.outcome == SimOutcome::Survived && b.outcome == SimOutcome::Survived;
        float clear = std::min(a.clearance, b.clearance);
        ok = ok && clear >= 2.f; // mirrors kMinClearance in Assist.cpp
        float score = std::min(clear, 30.f) - 1.f * d;
        std::printf("  delay %d: %s/%s clearance %.1f %s\n", d, outcome(a), outcome(b), clear, ok ? "<- candidate" : "");
        if (ok && score > bestScore + 1e-3f) { bestScore = score; chosen = d; }
    }
    auto now104 = runAt(104.0, 0, 140);
    std::printf("  now: %s, chosen delay %d, truth at chosen: %s, at chosen+1: %s\n", outcome(now104), chosen,
        chosen && truthAt(104.0, chosen) ? "survives" : "DIES", chosen && truthAt(104.0, chosen + 1) ? "survives" : "DIES");
    expect(now104.outcome == SimOutcome::Died && chosen > 0 && truthAt(104.0, chosen) && truthAt(104.0, chosen + 1),
        "picks a delay that truly survives, and one tick later does too");

    auto good = runAt(112.0, 0, 140);
    std::printf("\nWell-timed press at x=112: ghost %s, truth %s\n", outcome(good), truthAt(112.0, 0) ? "survives" : "DIES");
    expect(good.outcome == SimOutcome::Survived, "well-timed press is left alone");

    // Mid-air tap released before landing: no jump happens, so it must not be "launched".
    {
        PlayerSnap s; s.x = 0; s.y = 160; s.v = -2; s.onGround = false; s.valid = true;
        Ghost ghost(s, objs, bounds, cal, DT, VX);
        InputPlan plan; plan.pressAt = 1; plan.releaseAt = 4; plan.settleTicks = 12;
        auto r = ghost.run(plan, 200);
        std::printf("\nMid-air tap: %s at tick %d, launched=%d\n", outcome(r), r.deathStep, r.launched);
        expect(!r.launched, "a tap that causes no jump is not treated as launching one");
    }

    // ------------------------------------------------------------------ orbs
    // A yellow orb hanging in the air, then a row of floor spikes. The cube starts at the top of a jump
    // and falls through the orb: catching the orb clears the spikes, missing it lands on them.
    // Synthetic game rules: a press while touching fires the orb, holding into an orb fires it, a tap
    // released before touching it does not. The orb sets the velocity to ORB_V.
    {
        constexpr double ORB_V = 10.4;
        AABB orbBox { 60.f, 132.f, 96.f, 168.f };
        std::vector<AABB> spikes;
        for (float sx : { 100.f, 120.f, 140.f }) spikes.push_back({ sx, 90.f, sx + 12.f, 102.f });

        std::printf("\nOrbs: not learned yet -> ");
        {
            std::vector<LiveObject> objs(1);
            objs[0].rect = orbBox; objs[0].kind = ObjKind::Orb; objs[0].orbType = 11; objs[0].uid = 1;
            PlayerSnap st; st.x = 30; st.y = 190; st.v = 0; st.valid = true;
            Ghost gh(st, objs, bounds, cal, DT, VX);
            InputPlan pl; pl.pressAt = 4; pl.releaseAt = 30; pl.settleTicks = 12;
            auto r = gh.run(pl, 200);
            std::printf("%s (%s)\n", outcome(r), r.reason.c_str());
            expect(r.outcome == SimOutcome::Unsure, "an orb the ghost hasn't seen used makes it unsure");
        }

        // What the mod's game-side code reports after watching the player use the orb three times.
        for (int i = 0; i < 3; ++i) cal.observeOrb(11, Mode::Cube, false, false, ORB_V, false);
        cal.observeHoldEntry(false, true, 3);
        cal.observeHoldEntry(false, true, 4);
        expect(cal.orbImpulse(11, Mode::Cube, false, false).has_value(), "yellow orb learned from three uses");

        std::vector<LiveObject> objs;
        { LiveObject o; o.rect = orbBox; o.kind = ObjKind::Orb; o.orbType = 11; o.uid = 1; objs.push_back(o); }
        for (auto const& b : spikes) { LiveObject o; o.rect = b; o.kind = ObjKind::Hazard; objs.push_back(o); }

        auto truthOrb = [&](int pressAt, int releaseAt, bool& usedOrb) {
            Truth tt; tt.x = 30; tt.y = 190; tt.v = 0; tt.ground = false;
            bool used = false, ringSincePress = false;
            for (int st = 1; st <= 200; ++st) {
                bool pressNow = st == pressAt;
                bool hold = st >= pressAt && st < releaseAt;
                if (pressNow) ringSincePress = false;
                bool touching = tt.x - HALF < orbBox.maxX && tt.x + HALF > orbBox.minX && tt.y - HALF < orbBox.maxY && tt.y + HALF > orbBox.minY;
                bool fire = touching && !used && (pressNow || (hold && !ringSincePress));
                if (fire) {
                    tt.v = ORB_V; tt.ground = false; used = true; ringSincePress = true;
                    tt.x += VX * DT; tt.y += C * tt.v * DT;
                }
                else {
                    step(tt, hold);
                }
                if (tt.y - HALF <= FLOOR) { tt.y = FLOOR + HALF; tt.v = 0; tt.ground = true; }
                for (auto const& b : spikes) {
                    if (tt.x - HALF < b.maxX && tt.x + HALF > b.minX && tt.y - HALF < b.maxY && tt.y + HALF > b.minY) { usedOrb = used; return false; }
                }
                if (tt.ground && used) { usedOrb = used; return true; } // landed after the boost
            }
            usedOrb = used;
            return true;
        };
        auto ghostOrb = [&](int pressAt, int releaseAt) {
            PlayerSnap st; st.x = 30; st.y = 190; st.v = 0; st.valid = true;
            Ghost gh(st, objs, bounds, cal, DT, VX);
            InputPlan pl; pl.pressAt = pressAt; pl.releaseAt = releaseAt; pl.settleTicks = 12;
            return gh.run(pl, 200);
        };

        std::printf("\nShort tap (3 ticks) at different times; the cube touches the orb from about tick 15:\n");
        // "unsure" is an allowed answer (the mod then leaves the input alone); a confident wrong answer is not.
        int wrongOrb = 0, unsureOrb = 0;
        for (int p = 1; p <= 30; p += 2) {
            bool used = false;
            bool truthAlive = truthOrb(p, p + 3, used);
            auto r = ghostOrb(p, p + 3);
            bool ghostAlive = r.outcome == SimOutcome::Survived;
            if (r.outcome == SimOutcome::Unsure) ++unsureOrb;
            else if (ghostAlive != truthAlive || r.orbHit != used) ++wrongOrb;
            std::printf("  tap at %2d: ghost %-8s orb=%d (%s)   truth %s orb=%d\n", p, outcome(r), r.orbHit,
                r.reason.empty() ? "-" : r.reason.c_str(), truthAlive ? "survives" : "DIES", used);
        }
        std::printf("  -> %d confidently wrong, %d unsure (clicks at the orb's edge)\n", wrongOrb, unsureOrb);
        expect(wrongOrb == 0, "ghost is never confidently wrong about a tap, including whether the orb fires");
        expect(unsureOrb <= 2, "ghost is only unsure right at the orb's edge");

        // The early-click fix itself: a tap at tick 9 is released before reaching the orb.
        auto early = ghostOrb(9, 12);
        int chosen = 0;
        for (int d = 1; d <= 10 && !chosen; ++d) {
            auto a = ghostOrb(9 + d, 12 + d), b = ghostOrb(10 + d, 13 + d);
            if (a.outcome == SimOutcome::Survived && b.outcome == SimOutcome::Survived && a.orbHit && b.orbHit
                && std::min(a.clearance, b.clearance) >= 2.f) chosen = d;
        }
        bool usedA = false, usedB = false;
        bool truthChosen = chosen && truthOrb(9 + chosen, 12 + chosen, usedA) && truthOrb(10 + chosen, 13 + chosen, usedB);
        std::printf("\nEarly tap at 9: ghost %s; first robust delay that catches the orb: %d (truth: %s)\n",
            outcome(early), chosen, truthChosen ? "survives" : "DIES");
        expect(early.outcome == SimOutcome::Died && !early.orbHit, "early tap misses the orb and is flagged");
        expect(chosen > 0 && truthChosen && usedA, "a short delay lands the tap in the orb, and it truly survives");

        auto held = ghostOrb(5, 40);
        bool usedH = false;
        std::printf("Same press held into the orb: ghost %s orb=%d, truth %s\n", outcome(held), held.orbHit,
            truthOrb(5, 40, usedH) ? "survives" : "DIES");
        expect(held.outcome == SimOutcome::Survived && held.orbHit, "holding into the orb fires it (no fix needed)");

        // A second orb right after the first, while still holding: the rule for that hasn't been seen.
        objs.push_back([&] { LiveObject o; o.rect = { 100.f, 215.f, 136.f, 251.f }; o.kind = ObjKind::Orb; o.orbType = 11; o.uid = 2; return o; }());
        auto twoOrbs = ghostOrb(14, 80);
        std::printf("Holding through two orbs: ghost %s (%s)\n", outcome(twoOrbs), twoOrbs.reason.c_str());
        expect(twoOrbs.outcome == SimOutcome::Unsure, "holding into a second orb is 'unsure' until observed");
    }

    PlayerSnap ship; ship.x = 0; ship.y = 200; ship.mode = Mode::Ship; ship.valid = true;
    Ghost g2(ship, objs, bounds, cal, DT, VX);
    InputPlan p2; p2.pressAt = 1; p2.releaseAt = 10;
    auto r2 = g2.run(p2, 30);
    std::printf("\nUnlearned ship: %s (%s)\n", outcome(r2), r2.reason.c_str());
    expect(r2.outcome == SimOutcome::Unsure, "unlearned mode reports unsure instead of guessing");

    // ------------------------------------------------------------------ learning speed & robustness
    // A fresh calibration, a player jumping on flat ground. `before` switches the truth model to the other
    // order inside a tick (position moves with the velocity from *before* gravity is applied), which is
    // what the snapshot sees if it's taken mid-tick.
    auto learnFresh = [&](Calibration& fresh, bool before, int maxJumps, int junk, bool lagGround = false) {
        Truth tt; int stepN = 0;
        PlayerSnap pv = snap(tt);
        int jumps = 0;
        for (; jumps < maxJumps && !fresh.ready(Mode::Cube, false, false); ++jumps) {
            for (int k = 0; k < 120; ++k) {
                ++stepN;
                StepInput in; in.pressed = (k == 0); in.holding = (k < 5);
                double vOld = tt.v;
                bool jumped = false;
                if (in.holding && tt.ground) { tt.v = JUMP; tt.ground = false; jumped = true; }
                else tt.v = std::max(tt.v - G * DT, -15.0);
                tt.x += VX * DT;
                tt.y += C * (before && !jumped ? vOld : tt.v) * DT;
                if (tt.y - HALF <= FLOOR) { tt.y = FLOOR + HALF; tt.v = 0; tt.ground = true; } else tt.ground = false;
                auto cur = snap(tt);
                // What v1.2.0 met in the real game: the speed changes one snapshot before the
                // "on ground" flag clears.
                if (lagGround && jumped) cur.onGround = true;
                // Junk: a few ticks where something unseen shoved the player (bad velocity readings).
                if (junk > 0 && k == 40) { cur.v += 7.5; --junk; }
                fresh.observe(pv, cur, DT, in, stepN);
                pv = snap(tt);
            }
        }
        return jumps;
    };

    {
        Calibration fresh;
        int jumps = learnFresh(fresh, false, 40, 0);
        std::printf("\nFresh calibration ready after %d jumps\n", jumps);
        expect(fresh.ready(Mode::Cube, false, false) && jumps <= 3, "cube physics learned within 3 jumps");
    }
    {
        Calibration fresh;
        int jumps = learnFresh(fresh, false, 40, 0, true);
        std::printf("Ground flag clearing a tick late: ready after %d jumps\n", jumps);
        expect(fresh.ready(Mode::Cube, false, false) && jumps <= 3, "jumps are learned even when the ground flag clears a tick late");
    }
    {
        Calibration fresh;
        int jumps = learnFresh(fresh, false, 40, 3);
        auto g = fresh.accel(Mode::Cube, false, false, false, false, 1.f);
        std::printf("With 3 junk readings: ready after %d jumps, gravity %.3f\n", jumps, g ? *g : 0.0);
        expect(fresh.ready(Mode::Cube, false, false) && jumps <= 5 && g && std::abs(*g + G) < 0.01 * G,
            "a few bad readings are outvoted instead of blocking learning");
    }
    {
        Calibration fresh;
        int jumps = learnFresh(fresh, true, 40, 0);
        auto ys = fresh.yScale(false);
        std::printf("Other tick order: ready after %d jumps, picked velocity use %d (1 = before)\n",
            jumps, ys ? static_cast<int>(ys->use) : -1);
        expect(ys && ys->use == VelocityUse::Before && std::abs(ys->c - C) < 0.5, "the other tick order is detected");

        // Ghost vs ground truth in that world: early press at x=92 into the floor spike, delays 0..12.
        auto truthBefore = [&](double startX, int delay) {
            Truth tt; tt.x = startX;
            for (int st = 1; st <= 200; ++st) {
                bool hold = st >= 1 + delay && st < 1 + delay + 5;
                double vOld = tt.v; bool jumped = false;
                if (hold && tt.ground) { tt.v = JUMP; tt.ground = false; jumped = true; }
                else tt.v = std::max(tt.v - G * DT, -15.0);
                tt.x += VX * DT;
                tt.y += C * (!jumped ? vOld : tt.v) * DT;
                if (tt.y - HALF <= FLOOR) { tt.y = FLOOR + HALF; tt.v = 0; tt.ground = true; } else tt.ground = false;
                if (tt.x - HALF < 206 && tt.x + HALF > 194 && tt.y - HALF < 102 && tt.y + HALF > 90) return false;
            }
            return true;
        };
        std::vector<LiveObject> spike(1);
        spike[0].rect = { 194.f, 90.f, 206.f, 102.f }; spike[0].kind = ObjKind::Hazard;
        int wrong = 0;
        for (int d = 0; d <= 12; ++d) {
            PlayerSnap st; st.x = 92; st.y = FLOOR + HALF; st.onGround = true; st.valid = true;
            Ghost gh(st, spike, bounds, fresh, DT, VX);
            InputPlan pl; pl.pressAt = 1 + d; pl.releaseAt = pl.pressAt + 5; pl.settleTicks = 12;
            auto r = gh.run(pl, 140 + d);
            bool ghostAlive = r.outcome == SimOutcome::Survived;
            if (r.outcome != SimOutcome::Unsure && ghostAlive != truthBefore(92, d)) ++wrong;
        }
        expect(wrong == 0, "in that tick order the ghost still matches ground truth for every delay");
    }

    // ------------------------------------------------------------------ hold-into-orb window
    {
        Calibration c;
        bool priorYes = c.holdEntryRule(false, 50) == OrbRule::Yes && c.holdEntryRule(true, 2) == OrbRule::Unknown;
        c.observeHoldEntry(false, true, 2);
        c.observeHoldEntry(false, true, 3);
        c.observeHoldEntry(false, false, 30);
        bool window = c.holdEntryRule(false, 2) == OrbRule::Yes && c.holdEntryRule(false, 40) == OrbRule::No &&
            c.holdEntryRule(false, 10) == OrbRule::Unknown;
        c.observeHoldEntry(false, false, 3); // contradicts a hit at the same gap
        bool conflict = c.holdEntryRule(false, 3) == OrbRule::Unknown;
        std::printf("\nHold window: prior %d, learned window %d, conflict handled %d\n", priorYes, window, conflict);
        expect(priorYes && window && conflict, "hold-into-orb is learned as a time window after the press");
    }

    // ------------------------------------------------------------------ persistence
    {
        auto text = cal.serialize();
        Calibration loaded;
        bool okLoad = loaded.deserialize(text);
        auto g1 = cal.accel(Mode::Cube, false, false, false, false, 1.f), g2 = loaded.accel(Mode::Cube, false, false, false, false, 1.f);
        auto o1 = cal.orbImpulse(11, Mode::Cube, false, false), o2 = loaded.orbImpulse(11, Mode::Cube, false, false);
        int same = 0;
        for (int d = 0; d <= 12; ++d) {
            PlayerSnap st; st.x = 92; st.y = FLOOR + HALF; st.onGround = true; st.valid = true;
            Ghost a(st, objs, bounds, cal, DT, VX), b(st, objs, bounds, loaded, DT, VX);
            InputPlan pl; pl.pressAt = 1 + d; pl.releaseAt = pl.pressAt + 5; pl.settleTicks = 12;
            auto ra = a.run(pl, 140 + d), rb = b.run(pl, 140 + d);
            if (ra.outcome == rb.outcome && ra.deathStep == rb.deathStep && ra.steps == rb.steps) ++same;
        }
        std::printf("\nSaved calibration: %zu bytes; reloaded ready=%d, identical ghost runs %d/13\n",
            text.size(), loaded.ready(Mode::Cube, false, false), same);
        expect(okLoad && loaded.ready(Mode::Cube, false, false) && g1 && g2 && std::abs(*g1 - *g2) < 1e-6
            && o1 && o2 && std::abs(*o1 - *o2) < 1e-6 && same == 13, "save + load gives the exact same ghost");
        expect(!loaded.deserialize("something else\n"), "a foreign file is rejected");
    }

    std::printf("\n%s (%d failures)\n", failures ? "TESTS FAILED" : "ALL TESTS PASSED", failures);
    return failures ? 1 : 0;
}
