#include "Physics.hpp"
#include "Log.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace sp {
    // ---------------------------------------------------------------- modes

    char const* modeName(Mode mode) {
        switch (mode) {
            case Mode::Cube: return "Cube";
            case Mode::Ship: return "Ship";
            case Mode::Ball: return "Ball";
            case Mode::Ufo: return "UFO";
            case Mode::Wave: return "Wave";
            case Mode::Robot: return "Robot";
            case Mode::Spider: return "Spider";
            case Mode::Swing: return "Swing";
            default: return "?";
        }
    }

    char const* orbName(int orbType) {
        switch (static_cast<OrbType>(orbType)) {
            case OrbType::Yellow: return "yellow orb";
            case OrbType::Pink: return "pink orb";
            case OrbType::Blue: return "blue orb";
            case OrbType::Green: return "green orb";
            case OrbType::Black: return "black orb";
            case OrbType::Red: return "red orb";
            default: return "orb";
        }
    }

    bool isTwoWay(Mode mode) {
        return mode == Mode::Ship || mode == Mode::Ufo || mode == Mode::Wave || mode == Mode::Swing;
    }

    bool isSteered(Mode mode) {
        return mode == Mode::Ship || mode == Mode::Wave || mode == Mode::Swing;
    }

    bool isModelled(Mode mode) {
        return mode != Mode::Robot && mode != Mode::Spider && mode != Mode::Count;
    }

    bool releaseMatters(Mode mode) {
        return mode == Mode::Ship || mode == Mode::Wave;
    }

    namespace {
        // Holding the button changes gravity only for these.
        bool holdMatters(Mode mode) {
            return mode == Mode::Ship || mode == Mode::Robot;
        }

        // How sure the ghost must be that a click lands inside an orb, in units. The game's own touch test
        // may differ slightly from the object's box, so clicks this close to the edge are "unsure".
        constexpr float kOrbEdge = 1.5f;
        // How close to a surface still counts as standing on it.
        constexpr float kRestEps = 0.02f;

        struct Box {
            float minX, minY, maxX, maxY;

            static Box around(float cx, float cy, float hw, float hh) {
                return { cx - hw, cy - hh, cx + hw, cy + hh };
            }
            static Box of(AABB const& r) {
                return { r.minX, r.minY, r.maxX, r.maxY };
            }
            Box shrunk(float by) const {
                return { minX + by, minY + by, maxX - by, maxY - by };
            }
            bool overlaps(Box const& o) const {
                return minX < o.maxX && maxX > o.minX && minY < o.maxY && maxY > o.minY;
            }
            float gap(Box const& o) const {
                float dx = std::max({ o.minX - maxX, minX - o.maxX, 0.f });
                float dy = std::max({ o.minY - maxY, minY - o.maxY, 0.f });
                return std::sqrt(dx * dx + dy * dy);
            }
            float circleGap(float cx, float cy, float r) const {
                float nx = std::clamp(cx, minX, maxX);
                float ny = std::clamp(cy, minY, maxY);
                float dx = cx - nx, dy = cy - ny;
                return std::sqrt(dx * dx + dy * dy) - r;
            }
        };
    }

    // ---------------------------------------------------------------- robust estimates

    void Robust::add(double x) {
        if (!std::isfinite(x)) return;
        xs.push_back(x);
        if (xs.size() > kWindow) xs.erase(xs.begin());
    }

    namespace {
        double medianOf(std::vector<double> v) {
            std::sort(v.begin(), v.end());
            size_t n = v.size();
            return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
        }
    }

    std::optional<double> Robust::estimate(size_t minAgree, double relTol, double absTol) const {
        if (xs.size() < minAgree) return std::nullopt;
        double m = medianOf(xs);
        double tol = relTol * std::fabs(m) + absTol;
        double sum = 0.0;
        size_t agree = 0;
        for (double x : xs) {
            if (std::fabs(x - m) <= tol) {
                sum += x;
                ++agree;
            }
        }
        if (agree < minAgree || agree * 3 < xs.size() * 2) return std::nullopt;
        return sum / static_cast<double>(agree);
    }

    double Robust::agreement(double relTol, double absTol) const {
        if (xs.empty()) return 0.0;
        double m = medianOf(xs);
        double tol = relTol * std::fabs(m) + absTol;
        size_t agree = 0;
        for (double x : xs) {
            if (std::fabs(x - m) <= tol) ++agree;
        }
        return static_cast<double>(agree) / static_cast<double>(xs.size());
    }

    std::string describeFlagCounts(int const (&counts)[10]) {
        std::string out;
        for (int b = 0; b < 10; ++b) {
            if (!counts[b]) continue;
            if (!out.empty()) out += ", ";
            out += fmt::format("{} {}", kDisturbNames[b], counts[b]);
        }
        return out.empty() ? "none" : out;
    }

    // ---------------------------------------------------------------- calibration

    namespace {
        // How closely samples must agree. Physics in GD is deterministic, so good samples agree closely;
        // tolerances are relative because the game's time unit is measured, not assumed.
        constexpr double kAccelTol = 0.03;
        constexpr size_t kAccelAgree = 4;
        constexpr double kImpulseTol = 0.03;
        constexpr double kImpulseAbs = 0.05;
        constexpr size_t kImpulseAgree = 2;
        constexpr double kScaleTol = 0.02;
        constexpr size_t kScaleAgree = 6;
        constexpr double kSlopeTol = 0.03;
        constexpr size_t kSlopeAgree = 6;
        constexpr double kTerminalTol = 0.01;
        constexpr size_t kTerminalAgree = 2;
    }

    Calibration& Calibration::get() {
        static Calibration cal;
        return cal;
    }

    void Calibration::reset() {
        *this = Calibration();
    }

    uint32_t Calibration::shapeKey(Mode mode, bool mini, bool upside) const {
        return static_cast<uint32_t>(mode) | (mini ? 1u << 4 : 0u) | (upside ? 1u << 5 : 0u);
    }

    uint32_t Calibration::accelKey(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const {
        auto gm = static_cast<uint32_t>(std::clamp(std::lround(gravityMod * 100.f), 0l, 4000l));
        return this->shapeKey(mode, mini, upside) | (holding ? 1u << 6 : 0u) | (rising ? 1u << 7 : 0u) | (gm << 8);
    }

    void Calibration::announce(Mode mode, bool mini, bool upside) {
        auto key = this->shapeKey(mode, mini, upside);
        if (isModelled(mode) && !m_announced[key] && this->ready(mode, mini, upside)) {
            m_announced[key] = true;
            m_dirty = true;
            logInfo("Ghost learned {}{}{} physics", mini ? "mini " : "", modeName(mode), upside ? " (upside down)" : "");
        }
    }

    void Calibration::observe(PlayerSnap const& prev, PlayerSnap const& cur, double dt, StepInput const& input, int step) {
        if (input.pressed) m_lastPressStep = step;
        bool recentInput = (step - m_lastInputStep) <= 1;
        if (input.pressed || input.released) m_lastInputStep = step;

        if (!prev.valid || !cur.valid || dt <= 0.0) return;
        if (prev.dead || cur.dead || cur.platformer || cur.sideways) return;

        bool sameShape = prev.mode == cur.mode && prev.mini == cur.mini &&
            std::fabs(prev.gravityMod - cur.gravityMod) < 1e-4f;
        bool clean = sameShape && !prev.disturbed && !cur.disturbed;
        double dx = cur.x - prev.x;
        double dy = cur.y - prev.y;
        double dv = cur.v - prev.v;

        // ---- impulses: what a press does to the velocity
        bool pressRecent = (step - m_lastPressStep) <= 3;
        // Count possible jumps whatever happens to them, so the report can show which check rejects them.
        if ((cur.mode == Mode::Cube || cur.mode == Mode::Robot) && sameShape && prev.upside == cur.upside) {
            bool groundedNow = prev.onGround || cur.onGround || (step - m_lastGroundedStep) <= 2;
            if (groundedNow && std::fabs(dv) > 2.0 && std::fabs(cur.v) > std::fabs(prev.v) + 2.0) {
                ++m_jumpSeen;
                if (!clean) {
                    ++m_jumpDirty;
                    uint16_t why = prev.disturbedWhy | cur.disturbedWhy;
                    for (int b = 0; b < 10; ++b) if (why & (1 << b)) ++m_jumpDirtyFlags[b];
                }
                else if (!pressRecent && !input.holding) ++m_jumpNoPress;
            }
        }
        auto noteImpulseMove = [&](bool upsideBefore) {
            if (std::fabs(dv) < 2.0) return;
            m_impulseMoves.push_back({ dy / dt, prev.v, cur.v, upsideBefore });
            if (m_impulseMoves.size() > Robust::kWindow) m_impulseMoves.erase(m_impulseMoves.begin());
        };
        if (clean) {
            auto key = this->shapeKey(cur.mode, cur.mini, prev.upside);
            switch (cur.mode) {
                case Mode::Cube:
                case Mode::Robot: {
                    // A jump is a sudden speed-up away from the ground. Which snapshot the "on ground" flag
                    // clears in doesn't matter: the player only has to have been grounded a moment ago.
                    bool groundedNear = prev.onGround || cur.onGround || (step - m_lastGroundedStep) <= 2;
                    bool kicked = std::fabs(dv) > 2.0 && std::fabs(cur.v) > std::fabs(prev.v) + 2.0;
                    if (kicked && groundedNear && prev.upside == cur.upside && (pressRecent || input.holding)) {
                        m_impulse[key].add(cur.v);
                        noteImpulseMove(prev.upside);
                    }
                    break;
                }
                case Mode::Ufo: {
                    if (pressRecent && prev.upside == cur.upside && std::fabs(dv) > 1.5 && m_lastPressStep != -100) {
                        m_impulse[key].add(cur.v);
                        noteImpulseMove(prev.upside);
                        m_lastPressStep = -100; // one sample per press
                    }
                    break;
                }
                case Mode::Ball:
                case Mode::Swing: {
                    if (pressRecent && prev.upside != cur.upside) {
                        m_impulse[key].add(cur.v);
                        m_lastPressStep = -100;
                    }
                    break;
                }
                default:
                    break;
            }
        }

        if (prev.onGround) m_lastGroundedStep = std::max(m_lastGroundedStep, step - 1);
        if (cur.onGround) m_lastGroundedStep = step;

        // ---- free flight: gravity, velocity scale, terminal velocity
        bool airborne = !prev.onGround && !cur.onGround;
        if (clean && airborne && prev.upside == cur.upside && !recentInput && !input.pressed && !input.released) {
            if (cur.mode == Mode::Wave) {
                if (std::fabs(dx) > 0.05) {
                    m_waveSlope[cur.mini ? 1 : 0].add(std::fabs(dy / dx));
                }
            }
            else {
                bool holdKey = holdMatters(cur.mode) && input.holding;
                auto key = this->accelKey(cur.mode, cur.mini, cur.upside, holdKey, prev.v > 0.0, cur.gravityMod);
                if (std::fabs(dv) < 1e-7) {
                    if (std::fabs(cur.v) > 1.0) m_terminal[key].add(cur.v);
                }
                else {
                    m_accel[key].add(dv / dt);
                }

                // Position change against each candidate velocity; whichever fits consistently wins.
                auto& scales = m_yScale[cur.upside ? 1 : 0];
                double vAvg = 0.5 * (prev.v + cur.v);
                if (std::fabs(cur.v) > 1.0) scales[0].add(dy / (cur.v * dt));
                if (std::fabs(prev.v) > 1.0) scales[1].add(dy / (prev.v * dt));
                if (std::fabs(vAvg) > 1.0) scales[2].add(dy / (vAvg * dt));

                auto shape = this->shapeKey(cur.mode, cur.mini, cur.upside);
                auto it = m_vRange.find(shape);
                if (it == m_vRange.end()) {
                    m_vRange[shape] = { std::min(prev.v, cur.v), std::max(prev.v, cur.v) };
                }
                else {
                    it->second.first = std::min({ it->second.first, prev.v, cur.v });
                    it->second.second = std::max({ it->second.second, prev.v, cur.v });
                }
            }
        }

        this->announce(cur.mode, cur.mini, cur.upside);
    }

    std::optional<double> Calibration::accel(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const {
        bool holdKey = holdMatters(mode) && holding;
        auto it = m_accel.find(this->accelKey(mode, mini, upside, holdKey, rising, gravityMod));
        if (it != m_accel.end()) {
            if (auto a = it->second.estimate(kAccelAgree, kAccelTol, 1e-9)) return a;
        }
        // Cube, ball, UFO and swing fall the same way going up or down; borrow the other half if needed.
        if (mode != Mode::Ship && mode != Mode::Robot) {
            auto other = m_accel.find(this->accelKey(mode, mini, upside, holdKey, !rising, gravityMod));
            if (other != m_accel.end()) {
                if (auto a = other->second.estimate(kAccelAgree + 2, kAccelTol, 1e-9)) return a;
            }
        }
        return std::nullopt;
    }

    std::optional<double> Calibration::terminal(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const {
        bool holdKey = holdMatters(mode) && holding;
        auto it = m_terminal.find(this->accelKey(mode, mini, upside, holdKey, rising, gravityMod));
        if (it == m_terminal.end()) return std::nullopt;
        return it->second.estimate(kTerminalAgree, kTerminalTol, 0.01);
    }

    std::optional<double> Calibration::impulse(Mode mode, bool mini, bool upside) const {
        auto it = m_impulse.find(this->shapeKey(mode, mini, upside));
        if (it == m_impulse.end()) return std::nullopt;
        return it->second.estimate(kImpulseAgree, kImpulseTol, kImpulseAbs);
    }

    std::optional<YScale> Calibration::yScale(bool upside) const {
        auto const& scales = m_yScale[upside ? 1 : 0];
        std::optional<YScale> best;
        double bestAgreement = 0.0;
        for (int h = 0; h < 3; ++h) {
            auto c = scales[h].estimate(kScaleAgree, kScaleTol, 1e-6);
            if (!c) continue;
            double agreement = scales[h].agreement(kScaleTol, 1e-6);
            if (!best || agreement > bestAgreement + 1e-9) {
                best = YScale { *c, static_cast<VelocityUse>(h) };
                bestAgreement = agreement;
            }
        }
        return best;
    }

    std::optional<double> Calibration::impulseMoveFraction() const {
        Robust fractions;
        for (auto const& m : m_impulseMoves) {
            auto ys = this->yScale(m.upside);
            if (!ys || std::fabs(m.vCur - m.vPrev) < 2.0) continue;
            fractions.add((m.dyPerDt / ys->c - m.vPrev) / (m.vCur - m.vPrev));
        }
        return fractions.estimate(2, 0.0, 0.12);
    }

    std::optional<double> Calibration::waveSlope(bool mini) const {
        return m_waveSlope[mini ? 1 : 0].estimate(kSlopeAgree, kSlopeTol, 0.005);
    }

    bool Calibration::velocityInRange(Mode mode, bool mini, bool upside, double v) const {
        auto it = m_vRange.find(this->shapeKey(mode, mini, upside));
        if (it == m_vRange.end()) return false;
        return v >= it->second.first - 1.5 && v <= it->second.second + 1.5;
    }

    int Calibration::pressLatency() const {
        // Only trusted once it is consistent: at least 5 samples, all within one tick of each other.
        if (m_latencies.size() < 5) return 0;
        auto sorted = m_latencies;
        std::sort(sorted.begin(), sorted.end());
        if (sorted.back() - sorted.front() > 1) return 0;
        return std::clamp(sorted[sorted.size() / 2], 0, 8); // (an early sample means inputs land on the same tick)
    }

    void Calibration::notePressEffect(int latency) {
        m_latencies.push_back(latency);
        if (m_latencies.size() > 9) {
            m_latencies.erase(m_latencies.begin());
        }
    }

    bool Calibration::ready(Mode mode, bool mini, bool upside) const {
        if (!isModelled(mode)) return false;
        if (mode == Mode::Wave) return this->waveSlope(mini).has_value();
        if (!this->yScale(upside)) return false;
        auto fall = this->accel(mode, mini, upside, false, false, 1.f);
        switch (mode) {
            case Mode::Cube:
            case Mode::Ufo:
                return fall && this->impulse(mode, mini, upside) && this->impulseMoveFraction();
            case Mode::Ball:
            case Mode::Swing:
                return fall && this->impulse(mode, mini, upside) && this->impulseMoveFraction() &&
                    this->yScale(!upside) && this->accel(mode, mini, !upside, false, false, 1.f);
            case Mode::Ship:
                return this->accel(mode, mini, upside, true, true, 1.f) && fall;
            default:
                return false;
        }
    }

    std::string Calibration::describe(Mode mode, bool mini, bool upside) const {
        if (!isModelled(mode)) {
            return fmt::format("{}: passed through (not modelled)", modeName(mode));
        }
        return fmt::format(
            "{}{}: {}", mini ? "mini " : "", modeName(mode),
            this->ready(mode, mini, upside) ? "ready" : "learning"
        );
    }

    uint32_t Calibration::orbKey(int orbType, Mode mode, bool mini, bool upside) const {
        return this->shapeKey(mode, mini, upside) | (static_cast<uint32_t>(orbType & 0xff) << 8);
    }

    void Calibration::observeOrb(int orbType, Mode mode, bool mini, bool upsideBefore, double vAfter, bool flipped) {
        auto key = this->orbKey(orbType, mode, mini, upsideBefore);
        bool wasTrusted = this->orbImpulse(orbType, mode, mini, upsideBefore).has_value();
        m_orbImpulse[key].add(vAfter);
        auto& flips = m_orbFlip[key];
        (flipped ? flips.first : flips.second)++;
        if (!wasTrusted && this->orbImpulse(orbType, mode, mini, upsideBefore)) {
            m_dirty = true;
            logInfo(
                "Ghost learned the {} as {}{}{}{}", orbName(orbType), mini ? "mini " : "", modeName(mode),
                upsideBefore ? " (upside down)" : "", flipped ? ", it flips gravity" : ""
            );
        }
    }

    void Calibration::observeHoldEntry(bool afterRing, bool fired, int gap) {
        int i = afterRing ? 1 : 0;
        (fired ? m_holdYes[i] : m_holdNo[i])++;
        if (gap >= 0) {
            if (fired) m_holdMaxHit[i] = std::max(m_holdMaxHit[i], gap);
            else m_holdMinMiss[i] = std::min(m_holdMinMiss[i], gap);
        }
        m_dirty = true;
    }

    void Calibration::observeTapEntry(int gap, bool fired) {
        if (gap < 1) return;
        if (fired) m_tapMaxHit = std::max(m_tapMaxHit, gap);
        else m_tapMinMiss = std::min(m_tapMinMiss, gap);
        m_dirty = true;
    }

    std::optional<double> Calibration::orbImpulse(int orbType, Mode mode, bool mini, bool upside) const {
        auto it = m_orbImpulse.find(this->orbKey(orbType, mode, mini, upside));
        if (it == m_orbImpulse.end()) return std::nullopt;
        return it->second.estimate(kImpulseAgree, kImpulseTol, kImpulseAbs);
    }

    std::optional<bool> Calibration::orbFlips(int orbType, Mode mode, bool mini, bool upside) const {
        auto it = m_orbFlip.find(this->orbKey(orbType, mode, mini, upside));
        if (it == m_orbFlip.end()) return std::nullopt;
        auto [yes, no] = it->second;
        // Every observation must agree.
        if (yes > 0 && no == 0) return true;
        if (no > 0 && yes == 0) return false;
        return std::nullopt;
    }

    OrbRule Calibration::holdEntryRule(bool afterRing, int gap) const {
        int i = afterRing ? 1 : 0;
        int maxHit = m_holdMaxHit[i], minMiss = m_holdMinMiss[i];
        bool const anyMiss = minMiss < (1 << 20);
        // Never seen a held click fail to fire: GD's long-standing behaviour is that it fires (for the
        // first orb of a press; after another orb nothing is assumed until seen).
        if (!anyMiss) return (maxHit >= 0 || !afterRing) ? OrbRule::Yes : OrbRule::Unknown;
        // Seen both: fires within the window, not beyond it, unknown in between or where they overlap.
        if (gap <= maxHit && gap < minMiss) return OrbRule::Yes;
        if (gap >= minMiss && gap > maxHit) return OrbRule::No;
        if (maxHit < 0 && gap < minMiss) return afterRing ? OrbRule::Unknown : OrbRule::Yes;
        return OrbRule::Unknown;
    }

    OrbRule Calibration::tapEntryRule(int gap) const {
        if (gap <= m_tapMaxHit) return OrbRule::Yes;
        if (gap >= m_tapMinMiss) return OrbRule::No;
        // Without evidence a released tap is treated as a miss. If the game does buffer taps, a delay
        // that lands the press inside the orb fires it too, so this guess can't cause a worse outcome.
        if (m_tapMaxHit < 0) return OrbRule::No;
        return OrbRule::Unknown;
    }

    std::string Calibration::orbSummary() const {
        std::string out;
        for (int type : { 11, 12, 35, 13, 29, 32 }) {
            bool any = false;
            for (auto const& [key, st] : m_orbImpulse) {
                if (((key >> 8) & 0xff) == static_cast<uint32_t>(type) && st.estimate(kImpulseAgree, kImpulseTol, kImpulseAbs)) any = true;
            }
            if (any) {
                if (!out.empty()) out += ", ";
                out += orbName(type);
            }
        }
        return out.empty() ? "no orbs learned yet" : "orbs: " + out;
    }

    std::string Calibration::summary() const {
        std::string out;
        for (auto mode : { Mode::Cube, Mode::Ship, Mode::Ball, Mode::Ufo, Mode::Wave, Mode::Swing }) {
            bool any = this->ready(mode, false, false) || this->ready(mode, true, false) ||
                this->ready(mode, false, true) || this->ready(mode, true, true);
            if (!out.empty()) out += "  ";
            out += fmt::format("{}{}", modeName(mode), any ? ":ok" : ":--");
        }
        return out + "  |  " + this->orbSummary();
    }

    namespace {
        std::string describeRobust(Robust const& r, double relTol, double absTol, size_t minAgree) {
            if (r.xs.empty()) return "no samples";
            auto est = r.estimate(minAgree, relTol, absTol);
            return fmt::format(
                "n={} agree={:.0f}% {}", r.size(), r.agreement(relTol, absTol) * 100.0,
                est ? fmt::format("est={:.4g}", *est) : std::string("not trusted")
            );
        }

        std::string describeShape(uint32_t key) {
            return fmt::format(
                "{}{}{}", (key & 16) ? "mini " : "", modeName(static_cast<Mode>(key & 15)), (key & 32) ? " upside-down" : ""
            );
        }
    }

    std::string Calibration::report() const {
        std::string out = "Learning report\n";
        for (int up = 0; up < 2; ++up) {
            char const* names[3] = { "after", "before", "average" };
            for (int h = 0; h < 3; ++h) {
                if (m_yScale[up][h].xs.empty()) continue;
                out += fmt::format(
                    "  vertical scale ({}, {} gravity): {}\n", names[h], up ? "flipped" : "normal",
                    describeRobust(m_yScale[up][h], kScaleTol, 1e-6, kScaleAgree)
                );
            }
        }
        auto ys = this->yScale(false);
        out += fmt::format("  chosen tick order: {}\n", ys ? (ys->use == VelocityUse::After ? "after" : ys->use == VelocityUse::Before ? "before" : "average") : "none yet");
        auto f = this->impulseMoveFraction();
        out += fmt::format("  jump-tick movement: {} ({} raw samples)\n", f ? fmt::format("{:.2f}", *f) : std::string("not known"), m_impulseMoves.size());
        for (auto const& [k, r] : m_impulse) {
            out += fmt::format("  jump {}: {}\n", describeShape(k), describeRobust(r, kImpulseTol, kImpulseAbs, kImpulseAgree));
        }
        for (auto const& [k, r] : m_accel) {
            out += fmt::format(
                "  gravity {}{}{} x{:.2f}: {}\n", describeShape(k & 63), (k & 64) ? " holding" : "",
                (k & 128) ? " rising" : " falling", (k >> 8) / 100.0, describeRobust(r, kAccelTol, 1e-9, kAccelAgree)
            );
        }
        for (auto const& [k, r] : m_terminal) {
            out += fmt::format("  terminal {}: {}\n", describeShape(k & 63), describeRobust(r, kTerminalTol, 0.01, kTerminalAgree));
        }
        for (auto const& [k, r] : m_vRange) {
            out += fmt::format("  speed range {}: {:.2f} .. {:.2f}\n", describeShape(k), r.first, r.second);
        }
        for (int mini = 0; mini < 2; ++mini) {
            if (!m_waveSlope[mini].xs.empty()) {
                out += fmt::format("  wave slope{}: {}\n", mini ? " (mini)" : "", describeRobust(m_waveSlope[mini], kSlopeTol, 0.005, kSlopeAgree));
            }
        }
        for (auto const& [k, r] : m_orbImpulse) {
            auto fl = m_orbFlip.find(k);
            out += fmt::format(
                "  {} as {}: {}, flips {}/{}\n", orbName(static_cast<int>((k >> 8) & 0xff)), describeShape(k & 63),
                describeRobust(r, kImpulseTol, kImpulseAbs, kImpulseAgree),
                fl != m_orbFlip.end() ? fl->second.first : 0, fl != m_orbFlip.end() ? fl->second.first + fl->second.second : 0
            );
        }
        out += fmt::format(
            "  hold into orb: fired {} / not {} (fires up to {}t after the press, not from {}t); after another orb: fired {} / not {}; tap buffer: hit<={} miss>={}\n",
            m_holdYes[0], m_holdNo[0], m_holdMaxHit[0], m_holdMinMiss[0] >= (1 << 20) ? -1 : m_holdMinMiss[0],
            m_holdYes[1], m_holdNo[1], m_tapMaxHit, m_tapMinMiss >= (1 << 20) ? -1 : m_tapMinMiss
        );
        std::string lat;
        for (int l : m_latencies) lat += fmt::format(" {}", l);
        out += fmt::format("  press latency: {} (samples:{})\n", this->pressLatency(), lat.empty() ? " none" : lat);
        out += fmt::format(
            "  jump-like speed-ups seen: {} (rejected: {} touching something [{}], {} with no press)\n",
            m_jumpSeen, m_jumpDirty, describeFlagCounts(m_jumpDirtyFlags), m_jumpNoPress
        );
        return out;
    }

    std::string Calibration::readyList() const {
        std::string out;
        for (auto mode : { Mode::Cube, Mode::Ship, Mode::Ball, Mode::Ufo, Mode::Wave, Mode::Swing }) {
            for (bool mini : { false, true }) {
                if (!this->ready(mode, mini, false) && !this->ready(mode, mini, true)) continue;
                if (!out.empty()) out += ", ";
                out += fmt::format("{}{}", mini ? "mini " : "", modeName(mode));
            }
        }
        auto orbs = this->orbSummary();
        if (orbs != "no orbs learned yet") out += (out.empty() ? "" : "; ") + orbs;
        return out.empty() ? "nothing yet" : out;
    }

    // ---------------------------------------------------------------- persistence
    //
    // One record per line: a tag, a key, then the numbers. Unknown tags are skipped, so older files keep
    // loading if new kinds of measurement are added later.

    namespace {
        // Version 2: v1.2.0 could miss jumps and orb firings, so its files are not trusted.
        constexpr char const* kFormat = "starryprojection-calibration 2";

        void writeSamples(std::string& out, char const* tag, uint32_t key, Robust const& r) {
            if (r.xs.empty()) return;
            out += fmt::format("{} {}", tag, key);
            for (double x : r.xs) out += fmt::format(" {:.9g}", x);
            out += '\n';
        }
    }

    std::string Calibration::serialize() const {
        std::string out = kFormat;
        out += '\n';
        for (auto const& [k, r] : m_accel) writeSamples(out, "A", k, r);
        for (auto const& [k, r] : m_terminal) writeSamples(out, "T", k, r);
        for (auto const& [k, r] : m_impulse) writeSamples(out, "I", k, r);
        for (auto const& [k, r] : m_orbImpulse) writeSamples(out, "O", k, r);
        for (uint32_t up = 0; up < 2; ++up) {
            for (uint32_t h = 0; h < 3; ++h) writeSamples(out, "Y", up * 4 + h, m_yScale[up][h]);
            writeSamples(out, "W", up, m_waveSlope[up]);
        }
        for (auto const& m : m_impulseMoves) {
            out += fmt::format("N {} {:.9g} {:.9g} {:.9g}\n", m.upside ? 1 : 0, m.dyPerDt, m.vPrev, m.vCur);
        }
        for (auto const& [k, r] : m_vRange) out += fmt::format("R {} {:.9g} {:.9g}\n", k, r.first, r.second);
        for (auto const& [k, f] : m_orbFlip) out += fmt::format("F {} {} {}\n", k, f.first, f.second);
        out += fmt::format("H 0 {} {}\nH 1 {} {}\n", m_holdYes[0], m_holdNo[0], m_holdYes[1], m_holdNo[1]);
        out += fmt::format("G 0 {} {}\nG 1 {} {}\n", m_holdMaxHit[0], m_holdMinMiss[0], m_holdMaxHit[1], m_holdMinMiss[1]);
        out += fmt::format("P 0 {} {}\n", m_tapMaxHit, m_tapMinMiss);
        out += "L 0";
        for (int l : m_latencies) out += fmt::format(" {}", l);
        out += '\n';
        return out;
    }

    bool Calibration::deserialize(std::string const& text) {
        std::istringstream in(text);
        std::string line;
        if (!std::getline(in, line) || line != kFormat) return false;

        Calibration loaded;
        while (std::getline(in, line)) {
            std::istringstream ls(line);
            std::string tag;
            uint32_t key = 0;
            if (!(ls >> tag >> key)) continue;
            std::vector<double> nums;
            double x;
            while (ls >> x) nums.push_back(x);

            auto fill = [&](Robust& r) { for (double n : nums) r.add(n); };
            if (tag == "A") fill(loaded.m_accel[key]);
            else if (tag == "T") fill(loaded.m_terminal[key]);
            else if (tag == "I") fill(loaded.m_impulse[key]);
            else if (tag == "O") fill(loaded.m_orbImpulse[key]);
            else if (tag == "Y" && key / 4 < 2 && key % 4 < 3) fill(loaded.m_yScale[key / 4][key % 4]);
            else if (tag == "W" && key < 2) fill(loaded.m_waveSlope[key]);
            else if (tag == "N" && nums.size() == 3) loaded.m_impulseMoves.push_back({ nums[0], nums[1], nums[2], key != 0 });
            else if (tag == "R" && nums.size() == 2) loaded.m_vRange[key] = { nums[0], nums[1] };
            else if (tag == "F" && nums.size() == 2) loaded.m_orbFlip[key] = { static_cast<int>(nums[0]), static_cast<int>(nums[1]) };
            else if (tag == "H" && key < 2 && nums.size() == 2) {
                loaded.m_holdYes[key] = static_cast<int>(nums[0]);
                loaded.m_holdNo[key] = static_cast<int>(nums[1]);
            }
            else if (tag == "G" && key < 2 && nums.size() == 2) {
                loaded.m_holdMaxHit[key] = static_cast<int>(nums[0]);
                loaded.m_holdMinMiss[key] = static_cast<int>(nums[1]);
            }
            else if (tag == "P" && nums.size() == 2) {
                loaded.m_tapMaxHit = static_cast<int>(nums[0]);
                loaded.m_tapMinMiss = static_cast<int>(nums[1]);
            }
            else if (tag == "L") {
                for (double n : nums) loaded.m_latencies.push_back(static_cast<int>(n));
            }
        }

        // Don't re-announce what was already learned in an earlier session.
        for (auto mode : { Mode::Cube, Mode::Ship, Mode::Ball, Mode::Ufo, Mode::Wave, Mode::Swing }) {
            for (bool mini : { false, true }) {
                for (bool upside : { false, true }) {
                    if (loaded.ready(mode, mini, upside)) loaded.m_announced[loaded.shapeKey(mode, mini, upside)] = true;
                }
            }
        }
        *this = std::move(loaded);
        m_dirty = false;
        return true;
    }

    // ---------------------------------------------------------------- ghost

    Ghost::Ghost(
        PlayerSnap const& start, std::vector<LiveObject> const& objects, Bounds const& bounds,
        Calibration const& calibration, double dt, double xSpeed
    ) : m_start(start), m_objects(objects), m_bounds(bounds), m_cal(calibration), m_dt(dt), m_xSpeed(xSpeed) {}

    SimResult Ghost::run(InputPlan const& plan, int horizon) const {
        SimResult res;
        auto unsure = [&](int step, char const* why) {
            res.outcome = SimOutcome::Unsure;
            res.steps = step - 1;
            res.reason = why;
            return res;
        };

        Mode const mode = m_start.mode;
        bool const mini = m_start.mini;
        bool const twoWay = isTwoWay(mode);
        float const gm = m_start.gravityMod;
        float const hw = m_start.halfW;
        float const hh = m_start.halfH;
        float const ihw = hw * kInnerHitbox;
        float const ihh = hh * kInnerHitbox;

        bool upside = m_start.upside;
        double x = m_start.x;
        double y = m_start.y;
        double v = m_start.v;
        bool onGround = m_start.onGround;
        bool holding = plan.holding0;
        double const dx = m_xSpeed * m_dt;
        bool launched = false; // the press has taken the player off the ground
        int landedAt = 0;

        // Orb bookkeeping, mirroring the game's per-press rules.
        bool ringSincePress = plan.ringSincePress0;
        std::vector<int> enteredAt(m_objects.size(), -1);
        std::vector<char> firedThisPress(m_objects.size(), 0);

        for (int s = 1; s <= horizon; ++s) {
            bool const pressNow = plan.pressAt == s;
            if (pressNow) holding = true;
            if (plan.releaseAt == s) holding = false;

            if (pressNow) {
                ringSincePress = false;
                std::fill(firedThisPress.begin(), firedThisPress.end(), 0);
            }
            double const vStart = v;

            // ---- orbs the ghost is touching at the start of this tick
            bool impulseStep = false;
            {
                Box touch = Box::around(static_cast<float>(x) + m_start.offX, static_cast<float>(y) + m_start.offY, hw, hh);
                for (size_t i = 0; i < m_objects.size(); ++i) {
                    auto const& obj = m_objects[i];
                    if (obj.kind != ObjKind::Orb) continue;
                    Box ob = Box::of(obj.rect);
                    if (!touch.overlaps(ob)) {
                        enteredAt[i] = -1;
                        if (pressNow && !impulseStep && !firedThisPress[i] && !obj.used && touch.overlaps(ob.shrunk(-kOrbEdge))) {
                            return unsure(s, "click right at the edge of an orb");
                        }
                        continue;
                    }
                    if (enteredAt[i] < 0) enteredAt[i] = s;
                    if (impulseStep || firedThisPress[i]) continue;

                    OrbRule fire = OrbRule::No;
                    if (pressNow) {
                        fire = OrbRule::Yes;
                    }
                    else if (holding) {
                        // Already inside when the ghost started: the real game would have fired it by now.
                        if (enteredAt[i] == 1 && s == 1 && plan.pressAt != 1) {
                            fire = obj.used ? OrbRule::No : OrbRule::Unknown;
                        }
                        else {
                            int gap = plan.pressAt > 0 && s >= plan.pressAt ? s - plan.pressAt : s + plan.pressedTicksAgo;
                            fire = m_cal.holdEntryRule(ringSincePress, gap);
                        }
                    }
                    else if (plan.releaseAt > 0 && plan.releaseAt < s && plan.pressAt > 0 && enteredAt[i] == s) {
                        fire = m_cal.tapEntryRule(s - plan.releaseAt);
                    }

                    if (fire == OrbRule::No) continue;
                    if (fire == OrbRule::Unknown) return unsure(s, "orb timing not learned yet");
                    if (pressNow && !touch.overlaps(ob.shrunk(kOrbEdge))) {
                        return unsure(s, "click right at the edge of an orb");
                    }
                    if (obj.used) return unsure(s, "orb was already used this attempt");
                    if (mode == Mode::Wave) return unsure(s, "orb as wave");

                    auto imp = m_cal.orbImpulse(obj.orbType, mode, mini, upside);
                    auto flips = m_cal.orbFlips(obj.orbType, mode, mini, upside);
                    if (!imp || !flips) return unsure(s, "this orb not learned yet");
                    if (*flips) upside = !upside;
                    v = *imp;
                    onGround = false;
                    impulseStep = true;
                    firedThisPress[i] = 1;
                    ringSincePress = true;
                    res.orbHit = true;
                }
            }

            // ---- what the input does this step (an orb takes priority over the normal action)
            switch (impulseStep ? Mode::Count : mode) {
                case Mode::Cube:
                    // Holding on the ground jumps, whether the press is new or still held from before.
                    if (holding && onGround) {
                        auto j = m_cal.impulse(mode, mini, upside);
                        if (!j) return unsure(s, "cube jump not learned yet");
                        v = *j;
                        onGround = false;
                        impulseStep = true;
                    }
                    break;
                case Mode::Ufo:
                    if (pressNow) {
                        auto j = m_cal.impulse(mode, mini, upside);
                        if (!j) return unsure(s, "UFO jump not learned yet");
                        v = *j;
                        onGround = false;
                        impulseStep = true;
                    }
                    break;
                case Mode::Ball:
                    if (pressNow) {
                        if (!onGround) return unsure(s, "ball click in mid-air");
                        auto j = m_cal.impulse(mode, mini, upside);
                        if (!j) return unsure(s, "ball flip not learned yet");
                        upside = !upside;
                        v = *j;
                        onGround = false;
                        impulseStep = true;
                    }
                    else if (holding && onGround && s > plan.pressAt + 1) {
                        return unsure(s, "ball landed while still held");
                    }
                    break;
                case Mode::Swing:
                    if (pressNow) {
                        auto j = m_cal.impulse(mode, mini, upside);
                        if (!j) return unsure(s, "swing flip not learned yet");
                        upside = !upside;
                        v = *j;
                        onGround = false;
                        impulseStep = true;
                    }
                    break;
                default:
                    break;
            }

            // ---- integrate
            double dy;
            if (mode == Mode::Wave) {
                auto slope = m_cal.waveSlope(mini);
                if (!slope) return unsure(s, "wave slope not learned yet");
                int dir = holding ? 1 : -1;
                if (upside) dir = -dir;
                dy = dir * *slope * std::fabs(dx);
            }
            else {
                if (!impulseStep) {
                    bool rising = v > 0.0;
                    auto a = m_cal.accel(mode, mini, upside, holding, rising, gm);
                    if (!a) {
                        res.outcome = SimOutcome::Unsure;
                        res.steps = s - 1;
                        res.reason = fmt::format(
                            "gravity not learned yet for {}{}{} {}", mini ? "mini " : "", modeName(mode),
                            holding ? " holding" : "", rising ? "rising" : "falling"
                        );
                        return res;
                    }
                    double nv = v + *a * m_dt;
                    auto term = m_cal.terminal(mode, mini, upside, holding, rising, gm);
                    if (term && ((*a < 0.0 && nv < *term) || (*a > 0.0 && nv > *term))) {
                        nv = *term;
                    }
                    if (!onGround && !m_cal.velocityInRange(mode, mini, upside, nv)) {
                        return unsure(s, "faster than anything observed");
                    }
                    v = nv;
                }
                auto c = m_cal.yScale(upside);
                if (!c) return unsure(s, "vertical scale not learned yet");
                double vUse;
                if (impulseStep) {
                    double f = m_cal.impulseMoveFraction().value_or(
                        c->use == VelocityUse::After ? 1.0 : c->use == VelocityUse::Before ? 0.0 : 0.5
                    );
                    vUse = f * v + (1.0 - f) * vStart;
                }
                else {
                    vUse = c->use == VelocityUse::After ? v : c->use == VelocityUse::Before ? vStart : 0.5 * (vStart + v);
                }
                dy = c->c * vUse * m_dt;
            }

            double const prevBottom = y - hh;
            double const prevTop = y + hh;
            x += dx;
            y += dy;

            // ---- floor and ceiling (never deadly)
            bool contact = false;
            // Resting exactly on a surface counts as touching it: depending on the game's order inside a tick,
            // a player standing still may not sink into the floor at all during a tick.
            if (m_bounds.floor) {
                if (y - hh < *m_bounds.floor + kRestEps && dy <= 0.0) {
                    if (y - hh < *m_bounds.floor) y = *m_bounds.floor + hh;
                    v = 0.0;
                    if (!upside || twoWay) contact = true;
                }
            }
            else if (y - hh < m_bounds.exploredLo - 6.f) {
                return unsure(s, "below where the player has been");
            }
            if (m_bounds.ceiling) {
                if (y + hh > *m_bounds.ceiling - kRestEps && dy >= 0.0) {
                    if (y + hh > *m_bounds.ceiling) y = *m_bounds.ceiling - hh;
                    v = 0.0;
                    if (upside || twoWay) contact = true;
                }
            }
            else if ((twoWay || mode == Mode::Ball || upside) && y + hh > m_bounds.exploredHi + 6.f) {
                return unsure(s, "above where the player has been");
            }

            // ---- level objects
            float const cx = static_cast<float>(x) + m_start.offX;
            float cy = static_cast<float>(y) + m_start.offY;
            Box body = Box::around(cx, cy, hw, hh);

            // Landing / sliding on blocks first, like the game does before its inner-hitbox test.
            for (auto const& obj : m_objects) {
                if (obj.kind != ObjKind::Solid) continue;
                Box box = Box::of(obj.rect);
                Box probe { body.minX, body.minY - kRestEps, body.maxX, body.maxY + kRestEps };
                if (!probe.overlaps(box)) continue;
                if (obj.approximate) return unsure(s, "rotated block");

                float tol = static_cast<float>(std::fabs(dy)) + 2.f;
                bool fromAbove = dy <= 0.0 && prevBottom >= box.maxY - tol;
                bool fromBelow = dy >= 0.0 && prevTop <= box.minY + tol;
                if (fromAbove && (!upside || twoWay)) {
                    cy = box.maxY + hh;
                    v = 0.0;
                    contact = true;
                }
                else if (fromBelow && (upside || twoWay)) {
                    cy = box.minY - hh;
                    v = 0.0;
                    contact = true;
                }
                y = cy - m_start.offY;
                body = Box::around(cx, cy, hw, hh);
            }

            Box inner = Box::around(cx, cy, ihw, ihh);
            for (auto const& obj : m_objects) {
                Box box = Box::of(obj.rect);
                if (box.maxX < body.minX - 40.f || box.minX > body.maxX + 40.f) continue;

                switch (obj.kind) {
                    case ObjKind::Solid: {
                        if (inner.overlaps(box)) {
                            res.outcome = SimOutcome::Died;
                            res.deathStep = s;
                            res.steps = s;
                            res.reason = "ran into a block";
                            return res;
                        }
                        // Only the sides count as "close calls"; resting on top is normal.
                        if (inner.maxY > box.minY && inner.minY < box.maxY) {
                            res.clearance = std::min(res.clearance, inner.gap(box));
                        }
                        break;
                    }
                    case ObjKind::Hazard: {
                        float gap = obj.radius > 0.f ? body.circleGap(obj.centerX, obj.centerY, obj.radius) : body.gap(box);
                        bool hit = obj.radius > 0.f ? gap <= 0.f : body.overlaps(box);
                        if (hit) {
                            if (obj.approximate) return unsure(s, "rotated hazard");
                            res.outcome = SimOutcome::Died;
                            res.deathStep = s;
                            res.steps = s;
                            res.reason = obj.radius > 0.f ? "hit a saw" : "hit a spike";
                            return res;
                        }
                        res.clearance = std::min(res.clearance, std::max(gap, 0.f));
                        break;
                    }
                    case ObjKind::Slope:
                        if (body.overlaps({ box.minX - 2.f, box.minY - 2.f, box.maxX + 2.f, box.maxY + 2.f })) {
                            return unsure(s, "reached a slope");
                        }
                        break;
                    case ObjKind::Special:
                        if (body.overlaps({ box.minX - 2.f, box.minY - 2.f, box.maxX + 2.f, box.maxY + 2.f })) {
                            return unsure(s, "reached a portal / pad / special orb");
                        }
                        break;
                    case ObjKind::Orb:
                        break; // handled at the start of each tick
                }
            }

            if (impulseStep && plan.pressAt > 0 && s >= plan.pressAt) launched = true;
            if (launched && !landedAt && contact && !impulseStep) landedAt = s;
            res.launched = launched;
            res.landedAt = landedAt;
            onGround = contact;
            res.steps = s;

            if (plan.settleTicks > 0 && landedAt && s >= landedAt + plan.settleTicks) {
                res.outcome = SimOutcome::Survived;
                return res;
            }
        }

        res.outcome = SimOutcome::Survived;
        return res;
    }
}
