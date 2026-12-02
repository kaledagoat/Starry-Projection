#include "TrajectoryGhost.hpp"
#include "Log.hpp"

#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/HardStreak.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/RingObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/HardStreak.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>

#include <algorithm>
#include <cmath>

using namespace geode::prelude;

namespace sp {
    namespace {
        bool s_simulating = false;

        // Set for exactly as long as a simulation runs, even if it returns early.
        struct SimulationScope {
            SimulationScope() { s_simulating = true; }
            ~SimulationScope() { s_simulating = false; }
        };

        // The only objects the hidden copy is allowed to collide with. None of these change level state when
        // touched: blocks and slopes just push the player, hazards end up in destroyPlayer (intercepted).
        bool ghostMayTouch(GameObject* obj) {
            if (!obj) return false;
            switch (obj->m_objectType) {
                case GameObjectType::Solid:
                case GameObjectType::Hazard:
                case GameObjectType::AnimatedHazard:
                case GameObjectType::Slope:
                    return true;
                default:
                    return false;
            }
        }

        Mode modeOfPlayer(PlayerObject* p) {
            if (p->m_isShip) return Mode::Ship;
            if (p->m_isBird) return Mode::Ufo;
            if (p->m_isBall) return Mode::Ball;
            if (p->m_isDart) return Mode::Wave;
            if (p->m_isRobot) return Mode::Robot;
            if (p->m_isSpider) return Mode::Spider;
            if (p->m_isSwing) return Mode::Swing;
            return Mode::Cube;
        }

        struct Rect {
            float minX, minY, maxX, maxY;
            bool overlaps(AABB const& o, float grow = 0.f) const {
                return minX < o.maxX + grow && maxX > o.minX - grow && minY < o.maxY + grow && maxY > o.minY - grow;
            }
            float gap(AABB const& o) const {
                float dx = std::max({ o.minX - maxX, minX - o.maxX, 0.f });
                float dy = std::max({ o.minY - maxY, minY - o.maxY, 0.f });
                return std::sqrt(dx * dx + dy * dy);
            }
            float circleGap(float cx, float cy, float r) const {
                float nx = std::clamp(cx, minX, maxX), ny = std::clamp(cy, minY, maxY);
                return std::sqrt((cx - nx) * (cx - nx) + (cy - ny) * (cy - ny)) - r;
            }
        };

        constexpr float kOrbEdgeMargin = 1.5f;
        // How close (on top of how far it can travel meanwhile) a moving block or hazard may come before the
        // copy stops vouching for its path.
        constexpr float kMovingMargin = 15.f;
    }

    TrajectoryGhost& TrajectoryGhost::get() {
        static TrajectoryGhost ghost;
        return ghost;
    }

    bool TrajectoryGhost::simulating() {
        return s_simulating;
    }

    bool TrajectoryGhost::isGhost(PlayerObject const* player) const {
        return player && player == m_ghost;
    }

    void TrajectoryGhost::attach(PlayLayer* layer) {
        this->detach();
        if (!layer) return;

        // The copy and anything it spawns (particles, trails) live in a layer that is never drawn.
        auto hidden = CCLayer::create();
        if (!hidden) return;
        hidden->setVisible(false);
        layer->addChild(hidden, -1000);
        hidden->retain();
        m_hidden = hidden;

        auto ghost = PlayerObject::create(1, 1, layer, hidden, true);
        if (!ghost) {
            logWarn("Couldn't create the trajectory ghost; using the learned ghost instead");
            this->detach();
            return;
        }
        ghost->setVisible(false);
        hidden->addChild(ghost);
        ghost->retain();
        m_ghost = ghost;
        m_owner = layer;
    }

    void TrajectoryGhost::detach() {
        if (m_ghost) {
            m_ghost->removeFromParent();
            m_ghost->release();
            m_ghost = nullptr;
        }
        if (m_hidden) {
            m_hidden->removeFromParent();
            m_hidden->release();
            m_hidden = nullptr;
        }
        m_owner = nullptr;
    }

    bool TrajectoryGhost::ready(PlayLayer* layer) const {
        return m_ghost && layer && m_owner == layer && m_haveUpdateDt && m_haveCollisionDt;
    }

    std::string TrajectoryGhost::describe() const {
        if (!m_ghost) {
            return fmt::format(
                "game-physics ghost: not in a level right now; this session {} ticks simulated, {} stopped near a moving object",
                m_ticks, m_moverStops
            );
        }
        return fmt::format(
            "game-physics ghost: {}, update dt {:.5f}{}, collision dt {:.5f}{}, {} ticks simulated, {} stopped near a moving object",
            m_haveUpdateDt && m_haveCollisionDt ? "ready" : "waiting for the first tick",
            m_updateDt, m_haveUpdateDt ? "" : " (not seen)", m_collisionDt, m_haveCollisionDt ? "" : " (not seen)", m_ticks, m_moverStops
        );
    }

    void TrajectoryGhost::noteGhostDeath(GameObject* object) {
        m_dead = true;
        if (!object) {
            m_deathReason = "died";
            return;
        }
        switch (object->m_objectType) {
            case GameObjectType::Hazard:
            case GameObjectType::AnimatedHazard:
                m_deathReason = object->m_objectRadius > 0.f ? "hit a saw" : "hit a spike";
                break;
            case GameObjectType::Solid:
            case GameObjectType::Slope:
                m_deathReason = "ran into a block";
                break;
            default:
                m_deathReason = "died";
                break;
        }
    }

    void TrajectoryGhost::noteRealUpdateDt(float dt) {
        if (dt <= 0.f) return;
        m_updateDt = dt;
        m_haveUpdateDt = true;
    }

    void TrajectoryGhost::noteRealCollisionDt(float dt) {
        m_collisionDt = dt;
        m_haveCollisionDt = true;
    }

    // Make the hidden copy identical to the real player, as far as movement is concerned.
    bool TrajectoryGhost::sync(PlayerObject* real) {
        auto g = m_ghost;
        g->copyAttributes(real);

        // Same vehicle: switch modes off first, then on, so two are never active at once.
        if (g->m_isShip && !real->m_isShip) g->toggleFlyMode(false, true);
        if (g->m_isBird && !real->m_isBird) g->toggleBirdMode(false, true);
        if (g->m_isBall && !real->m_isBall) g->toggleRollMode(false, true);
        if (g->m_isDart && !real->m_isDart) g->toggleDartMode(false, true);
        if (g->m_isRobot && !real->m_isRobot) g->toggleRobotMode(false, true);
        if (g->m_isSpider && !real->m_isSpider) g->toggleSpiderMode(false, true);
        if (g->m_isSwing && !real->m_isSwing) g->toggleSwingMode(false, true);
        if (!g->m_isShip && real->m_isShip) g->toggleFlyMode(true, true);
        if (!g->m_isBird && real->m_isBird) g->toggleBirdMode(true, true);
        if (!g->m_isBall && real->m_isBall) g->toggleRollMode(true, true);
        if (!g->m_isDart && real->m_isDart) g->toggleDartMode(true, true);
        if (!g->m_isRobot && real->m_isRobot) g->toggleRobotMode(true, true);
        if (!g->m_isSpider && real->m_isSpider) g->toggleSpiderMode(true, true);
        if (!g->m_isSwing && real->m_isSwing) g->toggleSwingMode(true, true);

        bool realMini = real->m_vehicleSize < 0.9f;
        bool ghostMini = g->m_vehicleSize < 0.9f;
        if (realMini != ghostMini) g->togglePlayerScale(realMini, true);

        if (g->m_isUpsideDown != real->m_isUpsideDown) g->flipGravity(real->m_isUpsideDown, true);

        g->m_position = real->m_position;
        g->setPosition(real->getPosition());
        g->m_yVelocity = real->m_yVelocity;
        g->m_isOnGround = real->m_isOnGround;
        g->m_touchingGround = real->m_touchingGround;
        g->m_wasTouchingGround = real->m_wasTouchingGround;
        g->m_gravityMod = real->m_gravityMod;
        g->m_playerSpeed = real->m_playerSpeed;
        g->m_isGoingLeft = real->m_isGoingLeft;
        g->m_holdingButtons = real->m_holdingButtons;
        g->m_isDead = false;

        // Orbs are handled by StarryProjection's own rules, never by the game, so the copy starts touching none.
        if (g->m_touchingRings) g->m_touchingRings->removeAllObjects();
        g->m_touchedRings.clear();
        g->m_usedRings.clear();
        g->m_ringJumpedSincePress = real->m_ringJumpedSincePress;
        g->resetCollisionLog(true);

        return modeOfPlayer(g) == modeOfPlayer(real) && (g->m_vehicleSize < 0.9f) == realMini &&
            g->m_isUpsideDown == real->m_isUpsideDown;
    }

    SimResult TrajectoryGhost::run(
        PlayerObject* real, InputPlan const& plan, int horizon,
        std::vector<LiveObject> const& objects, Calibration const& cal
    ) {
        SimResult res;
        auto unsure = [&](int step, std::string why) {
            res.outcome = SimOutcome::Unsure;
            res.steps = step - 1;
            res.reason = std::move(why);
            return res;
        };
        if (!m_ghost || !m_owner || !real) return unsure(1, "trajectory ghost not available");

        SimulationScope scope;
        if (!this->sync(real)) return unsure(1, "couldn't copy the player's gamemode");

        auto g = m_ghost;
        auto layer = m_owner;
        m_dead = false;
        m_deathReason.clear();

        float const halfW = std::max(real->getObjectRect().size.width * 0.5f, 1.f);
        float const halfH = std::max(real->getObjectRect().size.height * 0.5f, 1.f);
        auto rectNow = [&] {
            float x = g->m_position.x, y = g->m_position.y;
            return Rect { x - halfW, y - halfH, x + halfW, y + halfH };
        };

        bool holding = plan.holding0;
        bool ringSincePress = plan.ringSincePress0;
        std::vector<int> enteredAt(objects.size(), -1);
        std::vector<char> firedThisPress(objects.size(), 0);
        bool launched = false;
        int landedAt = 0;

        if (holding) g->pushButton(PlayerButton::Jump);

        for (int s = 1; s <= horizon; ++s) {
            bool const pressNow = plan.pressAt == s;
            bool const releaseNow = plan.releaseAt == s;
            if (pressNow) {
                holding = true;
                ringSincePress = false;
                std::fill(firedThisPress.begin(), firedThisPress.end(), 0);
            }
            if (releaseNow) holding = false;

            Mode const mode = modeOfPlayer(g);
            bool const mini = g->m_vehicleSize < 0.9f;
            bool const upside = g->m_isUpsideDown;
            bool const groundedBefore = g->m_isOnGround;
            double const vBefore = g->m_yVelocity;
            float const yBefore = g->m_position.y;

            // ---- orbs: the game never fires them for the copy; the learned rules decide instead
            std::optional<double> orbVelocity;
            bool orbFlips = false;
            {
                Rect touch = rectNow();
                for (size_t i = 0; i < objects.size(); ++i) {
                    auto const& obj = objects[i];
                    if (obj.kind != ObjKind::Orb) continue;
                    if (!touch.overlaps(obj.rect)) {
                        enteredAt[i] = -1;
                        if (pressNow && !obj.used && touch.overlaps(obj.rect, kOrbEdgeMargin)) {
                            return unsure(s, "click right at the edge of an orb");
                        }
                        continue;
                    }
                    if (enteredAt[i] < 0) enteredAt[i] = s;
                    if (orbVelocity || firedThisPress[i]) continue;

                    OrbRule fire = OrbRule::No;
                    if (pressNow) fire = OrbRule::Yes;
                    else if (holding) {
                        if (enteredAt[i] == 1 && s == 1 && plan.pressAt != 1) fire = obj.used ? OrbRule::No : OrbRule::Unknown;
                        else {
                            int gap = plan.pressAt > 0 && s >= plan.pressAt ? s - plan.pressAt : s + plan.pressedTicksAgo;
                            fire = cal.holdEntryRule(ringSincePress, gap);
                        }
                    }
                    else if (plan.releaseAt > 0 && plan.releaseAt < s && plan.pressAt > 0 && enteredAt[i] == s) {
                        fire = cal.tapEntryRule(s - plan.releaseAt);
                    }

                    if (fire == OrbRule::No) continue;
                    if (fire == OrbRule::Unknown) return unsure(s, "orb timing not learned yet");
                    if (pressNow && !touch.overlaps(AABB { obj.rect.minX + kOrbEdgeMargin, obj.rect.minY + kOrbEdgeMargin,
                                                           obj.rect.maxX - kOrbEdgeMargin, obj.rect.maxY - kOrbEdgeMargin })) {
                        return unsure(s, "click right at the edge of an orb");
                    }
                    if (obj.used) return unsure(s, "orb was already used this attempt");
                    if (mode == Mode::Wave || (pressNow && (mode == Mode::Ball || mode == Mode::Swing || mode == Mode::Spider))) {
                        return unsure(s, fmt::format("orb as {}", modeName(mode)));
                    }
                    auto imp = cal.orbImpulse(obj.orbType, mode, mini, upside);
                    auto flips = cal.orbFlips(obj.orbType, mode, mini, upside);
                    if (!imp || !flips) return unsure(s, fmt::format("{} not learned yet as {}", orbName(obj.orbType), modeName(mode)));
                    orbVelocity = *imp;
                    orbFlips = *flips;
                    firedThisPress[i] = 1;
                    ringSincePress = true;
                    res.orbHit = true;
                }
            }

            // ---- input, then one tick of the game's own physics
            if (pressNow) g->pushButton(PlayerButton::Jump);
            if (releaseNow) g->releaseButton(PlayerButton::Jump);
            if (orbVelocity) {
                if (orbFlips) g->flipGravity(!g->m_isUpsideDown, true);
                g->m_yVelocity = *orbVelocity;
                g->m_isOnGround = false;
            }

            g->update(m_updateDt);

            // The copy only sees objects where they are right now. Anything a move trigger is pushing will be
            // somewhere else by the time the copy gets there, so a path that comes near one (allowing for how
            // far it can travel meanwhile) proves nothing either way: not a safe delay, not a sure death.
            {
                Rect body = rectNow();
                for (auto const& obj : objects) {
                    if (!obj.moving || (obj.kind != ObjKind::Hazard && obj.kind != ObjKind::Solid)) continue;
                    float const reachOfIt = kMovingMargin + obj.speed * static_cast<float>(s);
                    if (obj.rect.maxX < body.minX - reachOfIt || obj.rect.minX > body.maxX + reachOfIt) continue;
                    float gap = obj.radius > 0.f ? body.circleGap(obj.centerX, obj.centerY, obj.radius) : body.gap(obj.rect);
                    if (gap < reachOfIt) {
                        ++m_moverStops;
                        return unsure(s, "a moving block or hazard is close");
                    }
                }
            }

            g->resetCollisionLog(false);
            layer->checkCollisions(g, m_collisionDt, false);
            ++m_ticks;

            if (m_dead) {
                res.outcome = SimOutcome::Died;
                res.deathStep = s;
                res.steps = s;
                res.reason = m_deathReason;
                res.launched = launched;
                res.landedAt = landedAt;
                return res;
            }

            // ---- things the copy must not go near, and how close it came to hazards
            Rect body = rectNow();
            for (auto const& obj : objects) {
                if (obj.rect.maxX < body.minX - 40.f || obj.rect.minX > body.maxX + 40.f) continue;
                if (obj.kind == ObjKind::Special && body.overlaps(obj.rect, 2.f)) {
                    return unsure(s, "reached a portal / pad / special orb");
                }
                if (obj.kind == ObjKind::Hazard && !obj.approximate) {
                    float gap = obj.radius > 0.f ? body.circleGap(obj.centerX, obj.centerY, obj.radius) : body.gap(obj.rect);
                    res.clearance = std::min(res.clearance, std::max(gap, 0.f));
                }
            }

            // ---- did the press take the player somewhere, and has it come back down?
            bool const grounded = g->m_isOnGround;
            if (!launched && plan.pressAt > 0 && s >= plan.pressAt) {
                bool kicked = std::fabs(g->m_yVelocity - vBefore) > 2.0 || std::fabs(g->m_position.y - yBefore) > 10.f;
                if (res.orbHit || kicked || (groundedBefore && !grounded) || g->m_isUpsideDown != upside) launched = true;
            }
            if (launched && !landedAt && grounded && !groundedBefore) landedAt = s;
            res.steps = s;
            res.launched = launched;
            res.landedAt = landedAt;

            if (plan.settleTicks > 0 && landedAt && s >= landedAt + plan.settleTicks) {
                res.outcome = SimOutcome::Survived;
                return res;
            }
        }

        res.outcome = SimOutcome::Survived;
        return res;
    }
}

// ---------------------------------------------------------------------------------------------- hooks
//
// Everything below only changes behaviour while a simulation is running (and, where the function is
// about a player, only for the hidden copy). Outside of that, every call goes straight to the game.

using sp::TrajectoryGhost;

class $modify(SPGhostGameLayer, GJBaseGameLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriority("GJBaseGameLayer::collisionCheckObjects", Priority::VeryEarly);
    }

    void collisionCheckObjects(PlayerObject* player, std::vector<GameObject*>* objects, int count, float dt) {
        if (!TrajectoryGhost::simulating() || !TrajectoryGhost::get().isGhost(player) || !objects) {
            return GJBaseGameLayer::collisionCheckObjects(player, objects, count, dt);
        }
        // The game's own list is left untouched; the copy gets a filtered list of its own.
        std::vector<GameObject*> allowed;
        int n = std::min<int>(count, static_cast<int>(objects->size()));
        allowed.reserve(static_cast<size_t>(std::max(n, 0)));
        for (int i = 0; i < n; ++i) {
            auto obj = (*objects)[i];
            if (sp::ghostMayTouch(obj)) allowed.push_back(obj);
        }
        GJBaseGameLayer::collisionCheckObjects(player, &allowed, static_cast<int>(allowed.size()), dt);
    }

    int checkCollisions(PlayerObject* player, float dt, bool ignoreDamage) {
        if (!TrajectoryGhost::simulating() && player && player == m_player1) {
            TrajectoryGhost::get().noteRealCollisionDt(dt);
        }
        return GJBaseGameLayer::checkCollisions(player, dt, ignoreDamage);
    }

    bool canBeActivatedByPlayer(PlayerObject* player, EffectGameObject* object) {
        if (TrajectoryGhost::simulating()) return false;
        return GJBaseGameLayer::canBeActivatedByPlayer(player, object);
    }

    void playerTouchedRing(PlayerObject* player, RingObject* ring) {
        if (TrajectoryGhost::simulating()) return;
        GJBaseGameLayer::playerTouchedRing(player, ring);
    }

    void playerTouchedTrigger(PlayerObject* player, EffectGameObject* object) {
        if (TrajectoryGhost::simulating()) return;
        GJBaseGameLayer::playerTouchedTrigger(player, object);
    }

    void bumpPlayer(PlayerObject* player, EffectGameObject* object) {
        if (TrajectoryGhost::simulating()) return;
        GJBaseGameLayer::bumpPlayer(player, object);
    }

    // Event triggers ("on landing", "on jump", ...) must never fire for the copy.
    void gameEventTriggered(GJGameEvent event, int material, int playerID) {
        if (TrajectoryGhost::simulating()) return;
        GJBaseGameLayer::gameEventTriggered(event, material, playerID);
    }

    void flipGravity(PlayerObject* player, bool flip, bool noEffects) {
        if (TrajectoryGhost::simulating() && TrajectoryGhost::get().isGhost(player)) return;
        GJBaseGameLayer::flipGravity(player, flip, noEffects);
    }
};

class $modify(SPGhostPlayer, PlayerObject) {
    void update(float dt) {
        if (!TrajectoryGhost::simulating()) {
            if (auto pl = PlayLayer::get(); pl && this == pl->m_player1) {
                TrajectoryGhost::get().noteRealUpdateDt(dt);
            }
        }
        PlayerObject::update(dt);
    }

    void ringJump(RingObject* ring, bool skipCheck) {
        if (TrajectoryGhost::simulating() && TrajectoryGhost::get().isGhost(this)) return;
        PlayerObject::ringJump(ring, skipCheck);
    }

    void incrementJumps() {
        if (TrajectoryGhost::simulating() && TrajectoryGhost::get().isGhost(this)) return;
        PlayerObject::incrementJumps();
    }

    void playSpiderDashEffect(CCPoint from, CCPoint to) {
        if (TrajectoryGhost::simulating() && TrajectoryGhost::get().isGhost(this)) return;
        PlayerObject::playSpiderDashEffect(from, to);
    }

    void tryPlaceCheckpoint() {
        if (TrajectoryGhost::simulating() && TrajectoryGhost::get().isGhost(this)) return;
        PlayerObject::tryPlaceCheckpoint();
    }
};

class $modify(SPGhostObject, GameObject) {
    void playShineEffect() {
        if (TrajectoryGhost::simulating()) return;
        GameObject::playShineEffect();
    }
};

class $modify(SPGhostStreak, HardStreak) {
    void addPoint(CCPoint point) {
        if (TrajectoryGhost::simulating()) return;
        HardStreak::addPoint(point);
    }
};

class $modify(SPGhostPlayLayer, PlayLayer) {
    void playEndAnimationToPos(CCPoint position) {
        if (TrajectoryGhost::simulating()) return;
        PlayLayer::playEndAnimationToPos(position);
    }
};
