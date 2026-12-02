# v1.9.1
- UFO and ball: a press is only moved for a death that comes before your next tap. The ghost assumes no further taps, so it was moving UFO presses for deaths 100 to 140 ticks away, long after you'd have tapped again. Once a few of your taps in that mode are seen, deaths further out than your quickest tap-to-tap time are left to you, and delays there are capped at your usual tap-to-tap time
- Copy Log keeps the ghost's counters (ticks simulated, stops near moving objects) after you leave a level, and lists your UFO and ball rhythm too

# v1.9.0
- Moving blocks and hazards: the ghost only ever saw objects where they were at the moment of the decision. In levels full of move triggers it could call a delayed path "clear" that a sliding saw or block then hit, on the same tick the original input would have died (seen over and over in the last log). Objects near you are now watched every tick to see which are really moving, and a path that comes near one, allowing for how far it can travel meanwhile, counts as unsure: no fix relies on slipping past it, and an input whose outcome depends on it goes through as you made it
- Death lines say when a moving object was right where you died, and Copy Log counts how often the ghost stopped near one

# v1.8.1
- Straight fly and wave spam stay even: in ship, wave and swing a delay can't be longer than your own usual gap (before a press) or hold (before a release) in that mode, so a fast spam only ever gets a delay of a few ticks instead of up to 20, which left one long gap and then a short one. Slow flying keeps the full stage limit
- No more lag spikes from the ghost: each decision gets at most 3 ms in ship/wave/swing (8 ms for jumps). Past that the search stops and your input goes through as you made it. Searching up to 40 delays just for the log hint could hitch a frame and bunch clicks, most of all at high tick rates
- Copy Log shows how long decisions take (average, slowest, how many were cut short)

# v1.8.0
- Ship, wave and swing: an input is only moved when the death it leads to comes before you could act again. To judge a press the ghost has to guess when you'd let go, and to judge a release it has to assume you'd never press again, so a death further out than your quickest hold (or quickest gap between clicks) is one you'd have steered around yourself. Those inputs now go through untouched instead of being held back by up to 20 ticks
- Your hold and gap times are learned per mode while you play, and Copy Log shows them along with how many inputs were left alone this way

# v1.7.2
- Fixed: when a press was delayed and you were still holding when it went in, your release went through on time, so the game got a hold shorter by the whole delay. The ghost plans with your normal hold, so short fixes could miss an orb you'd have held into (Quantum's start: every fix of 13t or less died at the same saw, every fix of 15t or more worked). A delayed press now always moves its release by the same amount, so your hold reaches the game unchanged

# v1.7.1
- Fixed: your speed was only measured on ticks with no orb, pad or portal flag set. Some of those flags stay on through whole ship, UFO and spider sections, so predictions there stayed off ("speed not measured yet") until you reached a cube part. The speed is now taken whenever two ticks in a row agree, skipping only teleports

# v1.7.0
- Orbs are learned from far more of your uses: the game's "special orb" flag (which also goes up for ordinary orbs) no longer makes a use count as unclean
- "Holding into an orb" is learned as a time window after the press (it fired 42 times and not 17 in the last log, which the old yes/no rule couldn't express)
- Clicks the game hands over in the middle of a tick are recognised, so delayed clicks land on exactly the tick the ghost planned
- The learning report names the flags behind every rejected jump or orb sample, and counts mid-tick vs between-tick clicks

# v1.6.0
- A delayed jump must now land and settle safely within what the ghost can see. A delay that only stays alive until the ghost stops at a portal or pad no longer counts as a fix (in the last log these just moved the death past a ball-to-cube portal)
- Orb firings are matched to the orb with a small margin, picking the nearest one when two are close, so orbs get learned from far more of your uses
- How long the game takes to apply a click is measured over a wider window, and used only once the measurements agree

# v1.5.0
- The game's "accelerating" flag no longer blocks predictions or learning. It turns on during ordinary jumps and orb boosts, which blocked a whole level and kept jumps and orb effects from being learned
- Orb effects are learned unless a dash, force field or teleport is involved
- The learning report counts jump and orb detections, and why any were rejected

# v1.4.0
- New: the ghost now runs on the game's own physics, using a hidden copy of the player (the technique show-trajectory tools use). It is exact for every gamemode (robot and spider included), slopes and rotated hitboxes, and needs no learning before it can help
- The copy only collides with blocks, spikes, saws and slopes; triggers, event triggers, orbs, pads, portals, coins, jump counters, effects and trails are muted for it, and its deaths never reach the real game
- Orbs still use what was learned from your own orb uses; portals and pads still make the ghost hold back
- Robot releases can now be delayed too (a release too early cuts the jump short)
- Setting "Use game physics for the ghost" (on by default) switches back to the learned ghost if anything looks wrong
- Copy Log shows whether the game-physics ghost is active

# v1.3.0
- Fixed: jumps were never learned in the real game (the speed changes one snapshot before the game clears its "on ground" flag). Jumps are now detected by the sudden speed change near the ground
- Snapshots are taken at the start of each game tick, the same point a prediction starts from, so what the ghost learns lines up exactly with how it predicts
- Orb firings are also detected by the speed jump / gravity flip, not only the game's flag
- Saved physics from v1.2.0 is discarded once (it could contain a wrong orb rule)
- Copy Log now adds a learning report: every measurement with its sample count, agreement and value
- "Not predicting" reasons name the exact flag (e.g. "on a slope", "pushed by a force"); "gravity not learned" names the exact state

# v1.2.0
- Learns physics in about two jumps instead of dozens: it keeps a window of recent measurements and lets the majority outvote odd readings
- Works out the game's order of "move" and "gravity" inside a tick from what it sees, including on the tick a jump starts
- Remembers learned physics between sessions (calibration.txt in the mod's save folder)
- Fixed: the ghost could lose ground contact every other tick while standing still, making it misjudge jump timing
- Bigger stage limits: Light 4, Balanced 8, Strong 12, Max 20 ticks
- Every death line now says what happened to your last press; when no fix was safe, it says what delay would have been needed (or that none would help)

# v1.1.0
- Orb support: yellow, pink, red, blue, green and black orbs. The ghost learns what each orb does by watching you use it, then can move an early click onto an orb it would have missed
- The ghost also learns whether holding (or tapping) into an orb fires it, and stays hands-off until it knows
- Prediction now continues while touching an orb

# v1.0.0
- First version: ghost-checked input delay for cube, ship, ball, UFO, wave and swing
- Five prediction stages (F6), control panel with live log, copy, and desktop terminal (F9)
- Draggable SP button on mobile; stage and button position are remembered
- Panel colors and scale are configurable
