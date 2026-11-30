#include "Physics.hpp"
#include "Log.hpp"

#include <algorithm>
#include <cmath>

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

    // ---------------------------------------------------------------- stats

    void Stat::add(double x) {
        ++n;
        double delta = x - mean;
        mean += delta / n;
        m2 += delta * (x - mean);
    }

    double Stat::sd() const {
        return n > 1 ? std::sqrt(m2 / (n - 1)) : 0.0;
    }

    bool Stat::trusted(int minSamples, double relTol, double absTol) const {
        return n >= minSamples && sd() <= relTol * std::fabs(mean) + absTol;
    }

    // ---------------------------------------------------------------- calibration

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
        if (clean) {
            auto key = this->shapeKey(cur.mode, cur.mini, prev.upside);
            switch (cur.mode) {
                case Mode::Cube:
                case Mode::Robot: {
                    bool leftGround = prev.onGround && !cur.onGround && prev.upside == cur.upside;
                    if (leftGround && (pressRecent || input.holding) && std::fabs(dv) > 2.0) {
                        m_impulse[key].add(cur.v);
                    }
                    break;
                }
                case Mode::Ufo: {
                    if (pressRecent && prev.upside == cur.upside && std::fabs(dv) > 1.5 && m_lastPressStep != -100) {
                        m_impulse[key].add(cur.v);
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

        // ---- free flight: gravity, velocity scale, terminal velocity
        bool airborne = !prev.onGround && !cur.onGround;
        if (clean && airborne && prev.upside == cur.upside && !recentInput && !input.pressed && !input.released) {
            if (cur.mode == Mode::Wave) {
                if (std::fabs(dx) > 0.05) {
                    auto& slope = m_waveSlope[cur.mini ? 1 : 0];
                    double s = std::fabs(dy / dx);
                    if (slope.n < 6 || std::fabs(s - slope.mean) < 6.0 * slope.sd() + 0.05 * slope.mean) {
                        slope.add(s);
                    }
                }
            }
            else {
                bool holdKey = holdMatters(cur.mode) && input.holding;
                auto key = this->accelKey(cur.mode, cur.mini, cur.upside, holdKey, prev.v > 0.0, cur.gravityMod);
                if (std::fabs(dv) < 1e-7) {
                    if (std::fabs(cur.v) > 1.0) m_terminal[key].add(cur.v);
                }
                else {
                    auto& st = m_accel[key];
                    double a = dv / dt;
                    if (st.n < 6 || std::fabs(a - st.mean) < 6.0 * st.sd() + 0.25 * std::fabs(st.mean)) {
                        st.add(a);
                    }
                }

                if (std::fabs(cur.v) > 1.0) {
                    auto& cs = m_yScale[cur.upside ? 1 : 0];
                    double c = dy / (cur.v * dt);
                    if (cs.n < 6 || std::fabs(c - cs.mean) < 6.0 * cs.sd() + 0.05 * std::fabs(cs.mean)) {
                        cs.add(c);
                    }
                }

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

        auto announceKey = this->shapeKey(cur.mode, cur.mini, cur.upside);
        if (isModelled(cur.mode) && !m_announced[announceKey] && this->ready(cur.mode, cur.mini, cur.upside)) {
            m_announced[announceKey] = true;
            logInfo("Ghost learned {}{}{} physics", cur.mini ? "mini " : "", modeName(cur.mode), cur.upside ? " (upside down)" : "");
        }
    }

    std::optional<double> Calibration::accel(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const {
        bool holdKey = holdMatters(mode) && holding;
        auto it = m_accel.find(this->accelKey(mode, mini, upside, holdKey, rising, gravityMod));
        if (it != m_accel.end() && it->second.trusted(4, 0.08, 0.5)) {
            return it->second.mean;
        }
        // Cube, ball, UFO and swing fall the same way going up or down; borrow the other half if needed.
        if (mode != Mode::Ship && mode != Mode::Robot) {
            auto other = m_accel.find(this->accelKey(mode, mini, upside, holdKey, !rising, gravityMod));
            if (other != m_accel.end() && other->second.trusted(6, 0.05, 0.5)) {
                return other->second.mean;
            }
        }
        return std::nullopt;
    }

    std::optional<double> Calibration::terminal(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const {
        bool holdKey = holdMatters(mode) && holding;
        auto it = m_terminal.find(this->accelKey(mode, mini, upside, holdKey, rising, gravityMod));
        if (it != m_terminal.end() && it->second.trusted(2, 0.02, 0.05)) {
            return it->second.mean;
        }
        return std::nullopt;
    }

    std::optional<double> Calibration::impulse(Mode mode, bool mini, bool upside) const {
        auto it = m_impulse.find(this->shapeKey(mode, mini, upside));
        if (it != m_impulse.end() && it->second.trusted(2, 0.04, 0.05)) {
            return it->second.mean;
        }
        return std::nullopt;
    }

    std::optional<double> Calibration::yScale(bool upside) const {
        auto const& st = m_yScale[upside ? 1 : 0];
        if (st.trusted(6, 0.03, 0.01)) return st.mean;
        return std::nullopt;
    }

    std::optional<double> Calibration::waveSlope(bool mini) const {
        auto const& st = m_waveSlope[mini ? 1 : 0];
        if (st.trusted(6, 0.03, 0.005)) return st.mean;
        return std::nullopt;
    }

    bool Calibration::velocityInRange(Mode mode, bool mini, bool upside, double v) const {
        auto it = m_vRange.find(this->shapeKey(mode, mini, upside));
        if (it == m_vRange.end()) return false;
        return v >= it->second.first - 0.75 && v <= it->second.second + 0.75;
    }

    int Calibration::pressLatency() const {
        if (m_latencies.size() < 3) return 0;
        auto sorted = m_latencies;
        std::sort(sorted.begin(), sorted.end());
        return std::clamp(sorted[sorted.size() / 2], 0, 3);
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
                return fall && this->impulse(mode, mini, upside);
            case Mode::Ball:
            case Mode::Swing:
                return fall && this->impulse(mode, mini, upside) && this->yScale(!upside) &&
                    this->accel(mode, mini, !upside, false, false, 1.f);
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
        m_orbFlip[key].add(flipped ? 1.0 : 0.0);
        if (!wasTrusted && this->orbImpulse(orbType, mode, mini, upsideBefore)) {
            logInfo(
                "Ghost learned the {} as {}{}{}{}", orbName(orbType), mini ? "mini " : "", modeName(mode),
                upsideBefore ? " (upside down)" : "", flipped ? ", it flips gravity" : ""
            );
        }
    }

    void Calibration::observeHoldEntry(bool afterRing, bool fired) {
        int i = afterRing ? 1 : 0;
        auto before = this->holdEntryRule(afterRing);
        (fired ? m_holdYes[i] : m_holdNo[i])++;
        auto after = this->holdEntryRule(afterRing);
        if (after != before && after != OrbRule::Unknown) {
            logInfo(
                "Ghost learned: holding into an orb{} {} fire it",
                afterRing ? " after already using one" : "", after == OrbRule::Yes ? "does" : "does not"
            );
        }
    }

    void Calibration::observeTapEntry(int gap, bool fired) {
        if (gap < 1) return;
        if (fired) m_tapMaxHit = std::max(m_tapMaxHit, gap);
        else m_tapMinMiss = std::min(m_tapMinMiss, gap);
    }

    std::optional<double> Calibration::orbImpulse(int orbType, Mode mode, bool mini, bool upside) const {
        auto it = m_orbImpulse.find(this->orbKey(orbType, mode, mini, upside));
        if (it != m_orbImpulse.end() && it->second.trusted(2, 0.04, 0.05)) {
            return it->second.mean;
        }
        return std::nullopt;
    }

    std::optional<bool> Calibration::orbFlips(int orbType, Mode mode, bool mini, bool upside) const {
        auto it = m_orbFlip.find(this->orbKey(orbType, mode, mini, upside));
        // Every observation must agree.
        if (it == m_orbFlip.end() || it->second.n < 1) return std::nullopt;
        if (it->second.mean < 1e-9) return false;
        if (it->second.mean > 1.0 - 1e-9) return true;
        return std::nullopt;
    }

    OrbRule Calibration::holdEntryRule(bool afterRing) const {
        int i = afterRing ? 1 : 0;
        int yes = m_holdYes[i], no = m_holdNo[i];
        if (yes >= 2 && no == 0) return OrbRule::Yes;
        if (no >= 2 && yes == 0) return OrbRule::No;
        // Without evidence: holding into a fresh orb fires it (GD's long-standing behaviour). After an
        // orb was already used in the same press it is not assumed either way.
        if (yes == 0 && no == 0) return afterRing ? OrbRule::Unknown : OrbRule::Yes;
        if (yes > 0 && no == 0) return afterRing ? OrbRule::Unknown : OrbRule::Yes;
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
                if (((key >> 8) & 0xff) == static_cast<uint32_t>(type) && st.trusted(2, 0.04, 0.05)) any = true;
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
                            fire = m_cal.holdEntryRule(ringSincePress);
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
                    if (!a) return unsure(s, "gravity for this state not learned yet");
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
                dy = *c * v * m_dt;
            }

            double const prevBottom = y - hh;
            double const prevTop = y + hh;
            x += dx;
            y += dy;

            // ---- floor and ceiling (never deadly)
            bool contact = false;
            if (m_bounds.floor) {
                if (y - hh < *m_bounds.floor) {
                    y = *m_bounds.floor + hh;
                    v = 0.0;
                    if (!upside || twoWay) contact = true;
                }
            }
            else if (y - hh < m_bounds.exploredLo - 6.f) {
                return unsure(s, "below where the player has been");
            }
            if (m_bounds.ceiling) {
                if (y + hh > *m_bounds.ceiling) {
                    y = *m_bounds.ceiling - hh;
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
                if (!body.overlaps(box)) continue;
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
