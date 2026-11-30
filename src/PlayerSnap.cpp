#include "Physics.hpp"

#include <Geode/binding/PlayerObject.hpp>

#include <algorithm>

using namespace geode::prelude;

// Reading the real player. Kept apart from Physics.cpp so the ghost itself has no game dependencies.
namespace sp {
    namespace {
        Mode modeOf(PlayerObject* p) {
            if (p->m_isShip) return Mode::Ship;
            if (p->m_isBird) return Mode::Ufo;
            if (p->m_isBall) return Mode::Ball;
            if (p->m_isDart) return Mode::Wave;
            if (p->m_isRobot) return Mode::Robot;
            if (p->m_isSpider) return Mode::Spider;
            if (p->m_isSwing) return Mode::Swing;
            return Mode::Cube;
        }

    }

    PlayerSnap snapPlayer(PlayerObject* p) {
        PlayerSnap s;
        if (!p) return s;
        s.x = p->m_position.x;
        s.y = p->m_position.y;
        s.v = p->m_yVelocity;
        s.mode = modeOf(p);
        s.mini = p->m_vehicleSize < 0.8f;
        s.upside = p->m_isUpsideDown;
        s.onGround = p->m_isOnGround;
        s.gravityMod = p->m_gravityMod > 0.f ? p->m_gravityMod : 1.f;

        auto const& rect = p->getObjectRect();
        if (rect.size.width > 1.f && rect.size.width < 200.f && rect.size.height > 1.f && rect.size.height < 200.f) {
            s.halfW = rect.size.width * 0.5f;
            s.halfH = rect.size.height * 0.5f;
        }
        else {
            s.halfW = s.halfH = 15.f * std::max(p->m_vehicleSize, 0.1f);
        }
        // GD keeps the hitbox centred on the player.
        s.offX = 0.f;
        s.offY = 0.f;

        s.platformer = p->m_isPlatformer;
        s.dead = p->m_isDead;
        s.sideways = p->m_isSideways;
        s.locked = p->m_isLocked || p->m_controlsDisabled || p->m_inputsLocked;
        s.disturbedWhy = (p->m_touchedRing ? 1 : 0) | (p->m_touchedCustomRing ? 2 : 0) | (p->m_touchedGravityPortal ? 4 : 0) |
            (p->m_touchedPad ? 8 : 0) | (p->m_isDashing ? 16 : 0) | (p->m_isOnSlope ? 32 : 0) | (p->m_wasOnSlope ? 64 : 0) |
            (p->m_affectedByForces ? 128 : 0) | (p->m_wasTeleported ? 256 : 0) | (p->m_usedRingThisStep ? 512 : 0);
        s.disturbed = s.disturbedWhy != 0;
        s.unpredictableWhy = (p->m_isDashing ? 1 : 0) | (p->m_isOnSlope ? 2 : 0) | (p->m_wasOnSlope ? 4 : 0) |
            (p->m_affectedByForces ? 8 : 0) | (p->m_isAccelerating ? 16 : 0) | (p->m_wasTeleported ? 32 : 0);
        // Bit 16 (m_isAccelerating) is kept for the report but never blocks anything: in the game it turns on
        // during ordinary jumps and orb boosts.
        s.unpredictable = (s.unpredictableWhy & ~16) != 0;
        s.usedRing = p->m_usedRingThisStep;
        // (m_touchedCustomRing is not counted: it goes up for ordinary orbs too.)
        s.touchedPadOrPortal = p->m_touchedPad || p->m_touchedGravityPortal;
        s.valid = true;
        return s;
    }

}
