# StarryProjection

Fixes **early clicks**. When you press (or, in ship and wave, release) a moment too soon, StarryProjection can hold that input back for a few physics ticks, but **only** when a hidden ghost of your player proves that the later timing survives and the original timing doesn't.

## How it works

- A ghost copy of the player is stepped forward against a frozen copy of the nearby level. It never touches the real game.
- The ghost learns the game's physics by **watching you play**. For the first couple of jumps in each gamemode it only watches; after that it starts helping, and it remembers what it learned next time you play.
- For each press it compares "now" against every later tick up to the stage's limit. It only delays an input if the original timing dies, the later one survives, **and one tick later than that also survives**.
- Inputs are only ever delayed. They are never moved earlier, invented, or dropped.
- **Orbs** (yellow, pink, red, blue, green, black): the ghost learns what each orb does the first few times you use it. After that it can move an early click onto an orb you would have missed.

## Controls

- <cy>F6</c>: cycle the prediction stage
- <cy>F9</c>: open the control panel (pauses the level)
- **SP button** (mobile): tap to open the panel, drag to move it

Both keys can be rebound in the mod settings.

## Stages

| Stage | Max delay | Lookahead |
|---|---|---|
| Off | 0 | n/a |
| Light | 4 ticks (17 ms) | 110 ticks |
| Balanced | 8 ticks (33 ms) | 140 ticks |
| Strong | 12 ticks (50 ms) | 170 ticks |
| Max | 20 ticks (83 ms) | 200 ticks |

## Not covered

Robot, spider, platformer, dual mode, player 2 and rotated gameplay are passed through untouched. The ghost also stops trusting itself at portals, pads, speed changers, slopes, and dash, spider and teleport orbs, so it won't step in when one of those comes first.
