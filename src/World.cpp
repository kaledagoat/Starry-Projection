#include "World.hpp"
#include "Log.hpp"

#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/utils/cocos.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

using namespace geode::prelude;

namespace sp {
    namespace {
        std::optional<ObjKind> classify(GameObject* obj) {
            if (!obj || obj->m_isNoTouch) return std::nullopt;

            switch (obj->m_objectType) {
                case GameObjectType::Solid:
                case GameObjectType::Breakable:
                    if (obj->m_isPassable) return std::nullopt;
                    return ObjKind::Solid;

                case GameObjectType::Hazard:
                case GameObjectType::AnimatedHazard:
                    return ObjKind::Hazard;

                case GameObjectType::Slope:
                    return ObjKind::Slope;

                // Orbs whose effect the ghost learns by watching the player use them.
                case GameObjectType::YellowJumpRing:
                case GameObjectType::PinkJumpRing:
                case GameObjectType::GravityRing:
                case GameObjectType::GreenRing:
                case GameObjectType::DropRing:
                case GameObjectType::RedJumpRing:
                    return ObjKind::Orb;

                case GameObjectType::InverseGravityPortal:
                case GameObjectType::NormalGravityPortal:
                case GameObjectType::ShipPortal:
                case GameObjectType::CubePortal:
                case GameObjectType::YellowJumpPad:
                case GameObjectType::PinkJumpPad:
                case GameObjectType::GravityPad:
                case GameObjectType::InverseMirrorPortal:
                case GameObjectType::NormalMirrorPortal:
                case GameObjectType::BallPortal:
                case GameObjectType::RegularSizePortal:
                case GameObjectType::MiniSizePortal:
                case GameObjectType::UfoPortal:
                case GameObjectType::DualPortal:
                case GameObjectType::SoloPortal:
                case GameObjectType::WavePortal:
                case GameObjectType::RobotPortal:
                case GameObjectType::TeleportPortal:
                case GameObjectType::SpiderPortal:
                case GameObjectType::RedJumpPad:
                case GameObjectType::CustomRing:
                case GameObjectType::DashRing:
                case GameObjectType::GravityDashRing:
                case GameObjectType::SwingPortal:
                case GameObjectType::GravityTogglePortal:
                case GameObjectType::SpiderOrb:
                case GameObjectType::SpiderPad:
                case GameObjectType::TeleportOrb:
                    return ObjKind::Special;

                default:
                    break;
            }

            switch (obj->m_objectID) {
                // speed changers: 0.5x, 1x, 2x, 3x, 4x
                case 200: case 201: case 202: case 203: case 1334:
                    return ObjKind::Special;
                default:
                    return std::nullopt;
            }
        }

        bool isRightAngle(float degrees) {
            float r = std::fmod(std::fabs(degrees), 90.f);
            return r < 0.5f || r > 89.5f;
        }

        LiveObject makeLive(GameObject* obj, ObjKind kind) {
            LiveObject live;
            auto const& rect = obj->getObjectRect();
            live.rect = { rect.getMinX(), rect.getMinY(), rect.getMaxX(), rect.getMaxY() };
            live.centerX = rect.getMidX();
            live.centerY = rect.getMidY();
            live.kind = kind;
            live.objectID = obj->m_objectID;
            live.uid = obj->m_uniqueID;
            if (kind == ObjKind::Orb) live.orbType = static_cast<uint8_t>(obj->m_objectType);
            if (kind == ObjKind::Hazard && obj->m_objectRadius > 0.f) {
                // Circular hitboxes scale with the object.
                live.radius = obj->m_objectRadius * std::max(std::fabs(obj->getScaleX()), std::fabs(obj->getScaleY()));
            }
            else {
                live.approximate = !isRightAngle(obj->getRotation());
            }
            return live;
        }
    }

    World& World::get() {
        static World world;
        return world;
    }

    void World::clear() {
        m_static.clear();
        m_dynamic.clear();
        m_dynamicSorted.clear();
        m_maxStaticWidth = 0.f;
        m_maxDynamicWidth = 0.f;
        m_ticksSinceRefresh = 0;
        m_tick = 0;
        m_ready = false;
    }

    namespace {
        // How far a movable object may drift between refreshes and still be found.
        constexpr float kDriftMargin = 240.f;
    }

    void World::refreshDynamic() {
        m_ticksSinceRefresh = 0;
        m_dynamicSorted.clear();
        m_dynamicSorted.reserve(m_dynamic.size());
        m_maxDynamicWidth = 0.f;
        for (uint32_t i = 0; i < m_dynamic.size(); ++i) {
            auto const& rect = m_dynamic[i].object->getObjectRect();
            Slot slot { rect.getMinX(), rect.getMaxX(), i };
            m_maxDynamicWidth = std::max(m_maxDynamicWidth, slot.maxX - slot.minX);
            m_dynamicSorted.push_back(slot);
        }
        std::sort(m_dynamicSorted.begin(), m_dynamicSorted.end(), [](Slot const& a, Slot const& b) {
            return a.minX < b.minX;
        });
    }

    namespace {
        // Objects in groups are watched from a little behind the player to far enough ahead that their motion
        // is known well before the ghost could reach them.
        constexpr float kWatchBehind = 150.f;
        constexpr float kWatchAhead = 600.f;
        // Less than this per tick is jitter, not movement.
        constexpr float kMoveEpsilon = 0.05f;
    }

    void World::tick(float playerX) {
        if (!m_ready || m_dynamic.empty()) return;
        ++m_tick;
        int interval = m_dynamic.size() > 20000 ? 240 : 60;
        if (++m_ticksSinceRefresh >= interval) {
            this->refreshDynamic();
        }

        auto it = std::lower_bound(
            m_dynamicSorted.begin(), m_dynamicSorted.end(), playerX - kWatchBehind - m_maxDynamicWidth - kDriftMargin,
            [](Slot const& s, float x) { return s.minX < x; }
        );
        for (; it != m_dynamicSorted.end() && it->minX <= playerX + kWatchAhead + kDriftMargin; ++it) {
            auto& e = m_dynamic[it->index];
            auto const& rect = e.object->getObjectRect();
            float const x = rect.getMinX();
            float const y = rect.getMinY();
            int const since = m_tick - e.seenTick;
            if (e.seenTick >= 0 && since > 0 && since <= 8) {
                float const step = std::max(std::fabs(x - e.lastX), std::fabs(y - e.lastY)) / static_cast<float>(since);
                if (step > kMoveEpsilon) {
                    e.movedTick = m_tick;
                    e.speed = step;
                }
            }
            e.lastX = x;
            e.lastY = y;
            e.seenTick = m_tick;
        }
    }

    bool World::movingNear(float x, float y, float range) const {
        if (!m_ready) return false;
        auto it = std::lower_bound(
            m_dynamicSorted.begin(), m_dynamicSorted.end(), x - range - m_maxDynamicWidth - kDriftMargin,
            [](Slot const& s, float v) { return s.minX < v; }
        );
        for (; it != m_dynamicSorted.end() && it->minX <= x + range + kDriftMargin; ++it) {
            auto const& e = m_dynamic[it->index];
            if (!this->isMoving(e) || e.object->m_isGroupDisabled) continue;
            auto const& rect = e.object->getObjectRect();
            float dx = std::max({ rect.getMinX() - x, 0.f, x - rect.getMaxX() });
            float dy = std::max({ rect.getMinY() - y, 0.f, y - rect.getMaxY() });
            if (std::max(dx, dy) <= range) return true;
        }
        return false;
    }

    void World::build(PlayLayer* layer) {
        this->clear();
        if (!layer || !layer->m_objects) return;

        size_t solids = 0, hazards = 0, orbs = 0, unmodelled = 0;
        for (auto obj : CCArrayExt<GameObject*>(layer->m_objects)) {
            auto kind = classify(obj);
            if (!kind) continue;

            auto const& rect = obj->getObjectRect();
            Entry entry { obj, rect.getMinX(), rect.getMaxX(), *kind };

            switch (*kind) {
                case ObjKind::Solid: ++solids; break;
                case ObjKind::Hazard: ++hazards; break;
                case ObjKind::Orb: ++orbs; break;
                default: ++unmodelled; break;
            }

            // Anything in a group can be moved by triggers, so its position is read fresh every query.
            if (obj->m_groupCount > 0) {
                m_dynamic.push_back(entry);
            }
            else {
                m_maxStaticWidth = std::max(m_maxStaticWidth, entry.maxX - entry.minX);
                m_static.push_back(entry);
            }
        }

        std::sort(m_static.begin(), m_static.end(), [](Entry const& a, Entry const& b) {
            return a.minX < b.minX;
        });
        m_ready = true;
        this->refreshDynamic();

        logInfo(
            "Level indexed: {} blocks, {} hazards, {} orbs, {} portals/pads/slopes ({} can move)",
            solids, hazards, orbs, unmodelled, m_dynamic.size()
        );
    }

    void World::query(float x0, float x1, std::vector<LiveObject>& out) const {
        out.clear();
        if (!m_ready) return;

        auto first = std::lower_bound(
            m_static.begin(), m_static.end(), x0 - m_maxStaticWidth - 1.f,
            [](Entry const& e, float x) { return e.minX < x; }
        );
        for (auto it = first; it != m_static.end() && it->minX <= x1; ++it) {
            if (it->maxX < x0) continue;
            if (it->object->m_isGroupDisabled) continue;
            out.push_back(makeLive(it->object, it->kind));
        }

        auto dyn = std::lower_bound(
            m_dynamicSorted.begin(), m_dynamicSorted.end(), x0 - m_maxDynamicWidth - kDriftMargin,
            [](Slot const& s, float x) { return s.minX < x; }
        );
        for (auto it = dyn; it != m_dynamicSorted.end() && it->minX <= x1 + kDriftMargin; ++it) {
            auto const& entry = m_dynamic[it->index];
            auto obj = entry.object;
            if (obj->m_isGroupDisabled) continue;
            auto const& rect = obj->getObjectRect();
            if (rect.getMaxX() < x0 || rect.getMinX() > x1) continue;
            auto live = makeLive(obj, entry.kind);
            live.moving = this->isMoving(entry);
            live.speed = entry.speed;
            out.push_back(live);
        }
    }
}
