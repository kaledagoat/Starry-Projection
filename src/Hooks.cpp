#include "Assist.hpp"

#include <Geode/binding/PlayerObject.hpp>

#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

// Input and physics tick hooks. StarryProjection only ever *withholds* a jump input for a few ticks and then
// hands it to the game through the game's own handleButton, so the game does all of the real work.
class $modify(SPBaseGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        auto& assist = sp::Assist::get();
        if (!assist.injecting() && assist.intercept(this, down, button, isPlayer1)) {
            return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto& assist = sp::Assist::get();
        assist.beforeStep(this, dt);
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        assist.afterStep(this, dt);
    }
};

class $modify(SPPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        sp::Assist::get().onLevelInit();
        return PlayLayer::init(level, dontCreateObjects);
    }

    void setupHasCompleted() {
        PlayLayer::setupHasCompleted();
        sp::Assist::get().onLevelReady(this);
    }

    void resetLevel() {
        sp::Assist::get().onReset(this);
        PlayLayer::resetLevel();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        bool wasDead = player && player->m_isDead;
        PlayLayer::destroyPlayer(player, object);
        if (player && player->m_isDead && !wasDead) {
            sp::Assist::get().onDeath(this, player, object);
        }
    }

    void onQuit() {
        sp::Assist::get().onLevelExit();
        PlayLayer::onQuit();
    }
};
