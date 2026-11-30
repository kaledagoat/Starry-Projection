#pragma once

namespace sp {
    // Learned physics is kept in calibration.txt in the mod's save folder, so the ghost doesn't have to
    // relearn every time the game starts.
    void loadCalibration();
    // Writes the file if something new was learned (or always, with force).
    void saveCalibration(bool force);
}
