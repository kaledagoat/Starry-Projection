#include "CalibrationStore.hpp"
#include "FloatingButton.hpp"
#include "Log.hpp"
#include "Panel.hpp"
#include "Stages.hpp"

#include <Geode/loader/GameEvent.hpp>
#include <Geode/loader/Mod.hpp>
#include <Geode/loader/ModEvent.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/Notification.hpp>

using namespace geode::prelude;

namespace sp {
    namespace {
        int s_stage = -1;
    }

    int currentStage() {
        if (s_stage < 0) {
            s_stage = clampStage(Mod::get()->getSavedValue<int64_t>("stage", kDefaultStage));
        }
        return s_stage;
    }

    void setStage(int stage, bool announce) {
        s_stage = clampStage(stage);
        Mod::get()->setSavedValue<int64_t>("stage", s_stage);
        auto const& info = kStages[s_stage];
        if (s_stage == 0) {
            logInfo("Stage {}: {} (inputs untouched)", s_stage, info.name);
        }
        else {
            logInfo("Stage {}: {} (delay <= {}t, lookahead {}t)", s_stage, info.name, info.maxDelay, info.horizon);
        }
        if (announce && Mod::get()->getSettingValue<bool>("stage-toast")) {
            Notification::create(
                fmt::format("StarryProjection: {}", info.name),
                s_stage == 0 ? NotificationIcon::Info : NotificationIcon::Success,
                1.2f
            )->show();
        }
    }

    void cycleStage() {
        setStage((currentStage() + 1) % static_cast<int>(kStages.size()), true);
    }
}

$on_mod(Loaded) {
    sp::Log::init();
    sp::logInfo(
        "StarryProjection {} loaded on {}. Stage {} ({})",
        Mod::get()->getVersion().toVString(), GEODE_PLATFORM_NAME,
        sp::currentStage(), sp::kStages[sp::currentStage()].name
    );
    sp::loadCalibration();

    listenForSettingChanges<bool>("show-sp-button", [](bool) {
        sp::FloatingButton::refreshVisibility();
    });
    listenForSettingChanges<double>("sp-button-scale", [](double) {
        sp::FloatingButton::refreshLook();
    });
    listenForSettingChanges<int64_t>("sp-button-opacity", [](int64_t) {
        sp::FloatingButton::refreshLook();
    });
    listenForSettingChanges<ccColor3B>("panel-accent-color", [](ccColor3B) {
        sp::FloatingButton::refreshLook();
    });
    listenForSettingChanges<ccColor4B>("panel-bg-color", [](ccColor4B) {
        sp::FloatingButton::refreshLook();
    });
}

$on_game(Loaded) {
    listenForKeybindSettingPresses("cycle-stage-key", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) sp::cycleStage();
    });
    listenForKeybindSettingPresses("panel-key", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) sp::Panel::toggle();
    });
    sp::FloatingButton::install();
}

$on_game(Exiting) {
    sp::saveCalibration(true);
}

$on_game(TexturesLoaded) {
    sp::FloatingButton::install();
}
