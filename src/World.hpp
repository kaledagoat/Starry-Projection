#pragma once

#include <cstdint>
#include <vector>

class GameObject;
class PlayLayer;

namespace sp {
    enum class ObjKind : uint8_t {
        Solid,   // blocks: land on them, die if the inner hitbox enters them
        Hazard,  // spikes, saws: die on contact
        Slope,   // not modelled: the ghost stops trusting itself here
        Special, // portals, pads, dash/spider/teleport orbs, speed changers: not modelled
        Orb,     // yellow, pink, red, blue, green and black orbs: learned from the player
    };

    // Axis-aligned box in level coordinates.
    struct AABB {
        float minX = 0.f;
        float minY = 0.f;
        float maxX = 0.f;
        float maxY = 0.f;
    };

    // A level object as the ghost sees it for one simulation: a frozen copy of its hitbox.
    struct LiveObject {
        AABB rect;
        float centerX = 0.f;
        float centerY = 0.f;
        float radius = 0.f;    // > 0 for circular hitboxes (saws)
        ObjKind kind = ObjKind::Solid;
        bool approximate = false; // rotated by a non-right angle: the AABB is bigger than the real hitbox
        int objectID = 0;
        int uid = 0;              // the game's unique id for this object instance
        uint8_t orbType = 0;      // for ObjKind::Orb: the GameObjectType value
        bool used = false;        // for ObjKind::Orb: the real player already fired it this attempt
        bool moving = false;      // actually seen moving in the last second (a move trigger is pushing it)
        float speed = 0.f;        // how far it moved per tick when last seen moving
    };

    // Read-only index of the collidable objects in the current level, sorted by X so a lookahead
    // window can be pulled out cheaply. Nothing here writes to a GameObject.
    class World {
    public:
        static World& get();

        void clear();
        void build(PlayLayer* layer);
        bool ready() const { return m_ready; }
        size_t size() const { return m_static.size() + m_dynamic.size(); }
        size_t dynamicCount() const { return m_dynamic.size(); }

        // Every collidable object whose hitbox currently overlaps [x0, x1] horizontally.
        void query(float x0, float x1, std::vector<LiveObject>& out) const;

        // Called once per physics tick; re-sorts the movable objects every so often, and watches the ones
        // around the player to see which are really moving (most objects in groups never do).
        void tick(float playerX);

        // Is anything seen moving within `range` of this point? (For explaining deaths.)
        bool movingNear(float x, float y, float range) const;

    private:
        struct Entry {
            GameObject* object;
            float minX;
            float maxX;
            ObjKind kind;
            // movement tracking (only for objects in groups, only near the player)
            float lastX = 0.f;
            float lastY = 0.f;
            int seenTick = -1;
            int movedTick = -1000000;
            float speed = 0.f;
        };
        bool isMoving(Entry const& e) const { return m_tick - e.movedTick <= kMovingMemory; }
        static constexpr int kMovingMemory = 240; // ticks an object counts as moving after it last moved

        std::vector<Entry> m_static;  // never moved by triggers (no groups); sorted by minX
        std::vector<Entry> m_dynamic; // may move; positions re-read on refresh and on every hit
        float m_maxStaticWidth = 0.f;

        // Movable objects sorted by where they were at the last refresh.
        struct Slot {
            float minX;
            float maxX;
            uint32_t index;
        };
        void refreshDynamic();
        std::vector<Slot> m_dynamicSorted;
        float m_maxDynamicWidth = 0.f;
        int m_ticksSinceRefresh = 0;
        int m_tick = 0;
        bool m_ready = false;
    };
}
