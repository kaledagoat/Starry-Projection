# StarryProjection

A Geode mod for Geometry Dash 2.2 (built against **Geode SDK v6.1.0 / GD 2.2091**) that fixes early clicks: it holds back a press or release by a few physics ticks, but only when a hidden ghost of the player shows that the later timing survives and the original one doesn't. The real level state is never written to.

## Features

- **Ghost prediction.** On each player-1 jump press (and on releases in ship and wave), the ghost replays the next ticks for "now" and for every delay up to the stage limit. It delays only if *now* dies, the delay survives, the delay plus one tick also survives (so a one-tick timing error can't flip the outcome), and the ghost clears every hazard by at least 2 units.
- **Game-physics ghost (default).** A hidden copy of the player is re-synced from the real one before every prediction and stepped forward with the game's own `PlayerObject::update` and `GJBaseGameLayer::checkCollisions` (the "show trajectory" technique). It is exact for every gamemode, slopes and rotated hitboxes. While it runs, the copy's collision list is filtered to blocks, spikes, saws and slopes, and `destroyPlayer`, ring jumps, trigger activation, event triggers, gravity flips, jump counters, checkpoints, the end animation, shine/spider effects and wave trails are muted for it (see `src/TrajectoryGhost.cpp`). It lives in a layer that is never drawn. Orbs are applied from the learned orb effects, and portals/pads make it unsure. Turn off **Use game physics for the ghost** to fall back to the learned ghost below.
- **Self-calibrating physics (fallback).** The learned ghost does not hard-code GD's physics. It measures gravity, jump impulse, vertical scale, terminal velocity, wave slope and horizontal speed from the real player, separately for each gamemode, size, gravity direction and gravity modifier. Each measurement keeps a window of the last 32 samples; the estimate is the mean of the samples that agree with the median, so odd readings are outvoted. It also measures which velocity a tick's movement follows (after gravity, before it, or the average) and how much of a jump shows up on the tick it starts, instead of assuming the game's internal order. A cube is usually learned in two jumps. Learned physics is saved to `calibration.txt` in the mod's save folder and loaded on the next start; delete that file to make it relearn. Until a mode has been observed, the ghost reports "unsure" and inputs pass straight through.
- **Explains itself.** Copy Log adds a learning report (each measurement's samples, agreement and value) and tick figures. Every death line in the log says what happened to the last press (passed and why, unsure and why, or fixed). When the ghost foresaw a death but declined, it also reports the smallest delay that would have worked or that no delay would help.
- **Orbs.** Yellow, pink, red, blue, green and black orbs are simulated. Each one's effect (resulting velocity, and whether it flips gravity) is learned per gamemode, size and gravity direction from the times the real player uses it; the game's "an orb fired this tick" flag says when that happens. The ghost also learns whether holding into an orb fires it (before and after another orb in the same press) and whether a tap released just before touching one counts. A fresh click inside an orb always fires it; a click within 1.5 units of an orb's edge makes the ghost unsure. A press that did nothing may only be moved onto an orb, never turned into a different action.
- **Prediction stages (F6):** Off, Light, Balanced, Strong, Max. The stage is saved between sessions.
- **Control panel (F9 / SP button):** pauses the level and resumes it when closed. Shows the current stage with arrows to change it, calibration status, fix counters, and a live, color-coded log. Buttons: Copy Log, Clear, Terminal (desktop only), Settings.
- **Terminal (desktop):** on Windows, opens a console window that streams the log. Its close button is removed, because closing a console window would also close GD; use the panel button instead. On macOS, it opens Terminal.app tailing `starryprojection.log`.
- **Mobile SP button:** a draggable floating button above every screen. Tap opens the panel, drag moves it, and its position is saved as a fraction of the screen.
- **Customizable look:** background, accent, text and log-box colors, panel scale, log line count, and SP button scale and opacity.

## Source layout

| File | What it does |
|---|---|
| `src/Hooks.cpp` | `GJBaseGameLayer::handleButton` / `processCommands` and `PlayLayer` lifecycle hooks |
| `src/Assist.cpp` | Decision engine, the per-tick input queue, latency measurement, floor/ceiling learning |
| `src/Physics.cpp` | `Calibration` (learns physics) and `Ghost` (the simulator). No game headers: unit-testable |
| `src/PlayerSnap.cpp` | Read-only snapshot of the real `PlayerObject` |
| `src/World.cpp` | Read-only, X-sorted index of blocks, hazards, slopes and portals/orbs/pads |
| `src/Panel.cpp`, `src/FloatingButton.cpp` | UI |
| `src/Log.cpp`, `src/Terminal.cpp` | Live log, log file, desktop terminal |

## Building

### GitHub Actions (all platforms)

Push the repo to GitHub. `.github/workflows/multi-platform.yml` uses `geode-sdk/build-geode-mod` to build Windows, macOS, iOS, Android32 and Android64. Download the **Build Output** artifact and put the `.geode` file in your Geode `mods` folder.

### Locally

1. Install the [Geode CLI](https://docs.geode-sdk.org/getting-started/geode-cli), then run `geode sdk install` and `geode sdk install-binaries`.
2. Build with `geode build` (current desktop platform) or `geode build -p android64` (and so on).

Building needs Clang 19+ (or MSVC on Windows) and CMake 3.21+.

## Tuning notes

Constants you may want to adjust after playing:

- `kInnerHitbox` (`Physics.hpp`, 0.3): fraction of the player hitbox that must stay out of blocks.
- Landing tolerance in `Ghost::run` (`|dy| + 2` units): how far into a block top still counts as landing.
- `kMinClearance` (`Assist.cpp`, 2 units) and the 1-unit-per-tick delay penalty: how cautious fixes are.
- Stage table in `Stages.hpp`.

Turn on **Verbose log** in settings to see every pass-through decision and why.

## Limitations

- Player 1's jump button only. Player 2, dual mode, platformer, rotated gameplay, robot and spider are passed through.
- The ghost stops at portals, pads, speed changers, slopes, dash/spider/teleport orbs, and blocks or spikes rotated off a right angle. A fix is only made if the death comes before those.
- Orbs: an orb the ghost hasn't seen used in the current gamemode/size/gravity yet, an orb already used this attempt, or orbs while in wave mode all make the ghost unsure. Learned orb knowledge lasts for the game session.
- Objects moved by triggers are read at their current position. Their future motion inside the lookahead is not predicted.
- Floors and ceilings are learned when the player touches them. Flying and ball sections stay "unsure" near an edge until it has been touched once.

## Status

- **Compile-checked** against Geode v6.1.0 headers and the GD 2.2091 bindings for ARM64 (Android-style target), all source files.
- **Unit-tested:** `tests/ghost_test.cpp` trains the calibration on synthetic GD-like cube physics, then checks the ghost against brute-force ground truth: an early jump into a spike (delays 0 to 12), and a yellow orb before a spike row (15 tap timings, a held press, and two orbs in one hold). It also checks that a fresh calibration is ready within 3 jumps (also with junk readings mixed in), that the other in-tick order is detected and still matches ground truth, and that save + load reproduces identical predictions. The ghost is never confidently wrong; it is "unsure" only for clicks right at the orb's edge. It also covers a game that updates its "on ground" flag a tick after the speed changes. All 29 checks pass. The build command is at the top of the file; it needs no game or SDK, just a C++23 compiler and fmt headers.
- **Not yet run inside Geometry Dash.** The Windows console and macOS Terminal code paths were not compiled locally; CI compiles them.
- Geode's Index does not accept mods that are mostly AI-written. Build and use this locally.
