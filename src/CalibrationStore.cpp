#include "CalibrationStore.hpp"
#include "Log.hpp"
#include "Physics.hpp"

#include <Geode/loader/Mod.hpp>
#include <asp/fs/std.hpp>

#include <fstream>
#include <sstream>

using namespace geode::prelude;

namespace sp {
    namespace {
        std::optional<std::filesystem::path> storePath() {
            auto path = (Mod::get()->getSaveDir() / "calibration.txt").toStdPath();
            if (!path) return std::nullopt;
            return path.unwrap();
        }
    }

    void loadCalibration() {
        auto path = storePath();
        if (!path) return;
        std::ifstream in(*path);
        if (!in) {
            logInfo("No learned physics saved yet; the ghost will learn as you play");
            return;
        }
        std::stringstream text;
        text << in.rdbuf();
        auto& cal = Calibration::get();
        if (cal.deserialize(text.str())) {
            logInfo("Loaded learned physics from earlier sessions: {}", cal.readyList());
        }
        else {
            logWarn("Saved physics file is from a different version; starting fresh");
        }
    }

    void saveCalibration(bool force) {
        auto& cal = Calibration::get();
        if (!force && !cal.dirty()) return;
        auto path = storePath();
        if (!path) return;
        std::ofstream out(*path, std::ios::out | std::ios::trunc);
        if (!out) {
            log::warn("StarryProjection: could not write {}", path->string());
            return;
        }
        out << cal.serialize();
        cal.markSaved();
    }
}
