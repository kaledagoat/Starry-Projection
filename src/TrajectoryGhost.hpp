#pragma once

#include "Physics.hpp"

#include <vector>

class GameObject;
class PlayLayer;
class PlayerObject;

namespace cocos2d {
    class CCLayer;
}

namespace sp {
    // A hidden copy of the player that is stepped forward with the game's own physics and collision code
    // (the technique "show trajectory" tools use). Gives exact results for every gamemode, slopes and
    // rotated hitboxes, without having to learn anything first.
    //
    // While it runs, the copy only collides with blocks, spikes, saws and slopes, and every game function
    // that could change the level (triggers, orbs, pads, portals, coins, event triggers, jump counters,
    // the death screen, ...) is muted for it. See the hooks in TrajectoryGhost.cpp.
    class TrajectoryGhost {
    public:
        static TrajectoryGhost& get();

        void attach(PlayLayer* layer);
        void detach();
        bool ready(PlayLayer* layer) const;

        // Same contract as Ghost::run: replays `plan` from the real player's current state.
        SimResult run(
            PlayerObject* real, InputPlan const& plan, int horizon,
            std::vector<LiveObject> const& objects, Calibration const& calibration
        );

        // ---- used by the hooks
        static bool simulating();
        bool isGhost(PlayerObject const* player) const;
        void noteGhostDeath(GameObject* object);
        void noteRealUpdateDt(float dt);
        void noteRealCollisionDt(float dt);

        int ticksSimulated() const { return m_ticks; }
        std::string describe() const;

    private:
        bool sync(PlayerObject* real);

        PlayLayer* m_owner = nullptr;
        cocos2d::CCLayer* m_hidden = nullptr; // retained
        PlayerObject* m_ghost = nullptr;      // retained
        float m_updateDt = 0.f;
        float m_collisionDt = 0.f;
        bool m_haveUpdateDt = false;
        bool m_haveCollisionDt = false;
        bool m_dead = false;
        std::string m_deathReason;
        int m_ticks = 0;
        int m_moverStops = 0; // simulations stopped because a moving object came close
    };
}
