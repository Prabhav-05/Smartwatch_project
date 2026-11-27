# Watch arcade

Navigate to **Games** (after Find phone) and hold the top button to open it.
Tap top/bottom to choose Tilt Maze, Snake, or Flappy Bird. Hold top to see the
instructions, then tap top to start. Hold bottom in the menu to close the arcade.

| Game | Controls | Goal |
|---|---|---|
| Tilt Maze | On the instructions screen, tap bottom to choose one of 10 levels, then tap top and hold still for roughly half a second to centre. Tilt to roll; tap top to recenter or bottom to brake. | Reach each level's outlined goal within 90 seconds. A 1.5-second result leads automatically to the next level. Each course has its own saved best time. |
| Snake | Tap top to turn left and bottom to turn right, relative to the snake’s direction of travel. Only one turn is accepted per movement step, as in the original controls. | All four edges wrap to the opposite side. Eat dots and avoid your own body. Each dot earns 10 points and increases speed. Immediate reversals are rejected. |
| Flappy Bird | Tap either button to flap; gravity pulls the bird down between taps. | Fly through wide pipe gaps. Each passed pipe earns one point. Hitting a pipe or the floor ends the round. |

During any game, **hold top to pause** and **hold bottom to return to the game
menu**. On the pause screen, top resumes and bottom opens the menu. On the result
screen, **hold top to retry** or **hold bottom to open the menu**. Short taps
(including double taps) are ignored on every final win/game-over screen. Rapid top taps stay in the arcade;
the normal double-press Home shortcut is suspended while the arcade is open.
Holding both buttons for two seconds still enters USB mode and pauses the game.

The screen stays awake during play. A call, notification, timer alert, or firmware
update pauses the game. Dismiss the overlay, then explicitly resume. Thirty
seconds without game input or three minutes of uninterrupted play also pauses
it. Paused/menu screens eventually sleep and return to the clock; leaving the
Games page ends the current run. Best scores/times survive reboots in NVS, in a
separate `arcade_v1` namespace. Best records are written only when they improve;
the last started maze level is written only when it changes.

Tilt Maze has **10 repeatable, distinct courses**, with different routes and
start/goal corners. The header shows the current level. Every level is available
from the instructions screen; tap bottom to cycle and hold bottom to return to
the game menu. Your last started level is remembered after restart, and the
original course's best time is retained as the level 1 record. Clearing level 10
shows completion; hold top to start again at level 1. A call or notification during the
between-level result pauses progression until you explicitly resume.

Tilt Maze requests fresh accelerometer FIFO batches every 40 ms without enabling
the gyroscope. A lighter steering filter and a time-based velocity response reduce lag. Collision-checked corner assistance prevents small alignment errors from wedging the ball at junctions. Brief sensor delays freeze physics; a full second without fresh data pauses play.
Normal motion batching resumes on pause or exit. If the MPU board is mounted
rotated relative to the display, adjust `GAME_TILT_SWAP_XY`,
`GAME_TILT_INVERT_X`, and `GAME_TILT_INVERT_Y` in `config.h`.

The renderer reuses the grayscale compositor and changed-row transfers. Physics
advances in small bounded steps without blocking the Bluetooth/event loop.

## Validation

```bash
DEVELOPER_DIR=/Library/Developer/CommandLineTools make -C firmware/test test
DEVELOPER_DIR=/Library/Developer/CommandLineTools make -C firmware/preview U8G2=../.pio/libdeps/xiao/U8g2/src
cd firmware
pio run -e xiao
```

Rule tests cover maze reachability, wall collisions, timeout/win, Snake growth,
edge wrapping, relative turns at all four headings, rapid-tap protection, self-collision/tail
movement, fruit placement, and Flappy Bird scoring, collisions and pipe recycling.
Flappy replays reach 20 pipes at both 33 ms and 150 ms control intervals across
ten seeds; this checks playability against the OLED transfer budget. The real-UI preview harness checks game navigation,
notification pause, resume, and rapid-turn routing, and exports
`firmware/preview/screens/games.png`.
All ten maze courses are checked for distinct layouts and traversed using the
actual ball physics. The UI harness also steers from rendered ball pixels to
check automatic advancement, interruption during a level result, level selection
and final completion/restart. Result-screen checks cover ignored taps and
hold-only retry/menu actions for maze wins, maze timeouts and Flappy losses. Level previews are exported to
`firmware/preview/screens/maze_levels.png`.

The Snake controls and wrapping rules were compared with this
[online implementation](https://github.com/jonahsat/Snake). The watch code is
implemented locally for its two buttons and display; no Python game assets are used.

No separate calibration recording is needed initially: use the built-in centering
step. If right/down tilt moves the ball in the wrong screen direction, the MPU
mounting axes need checking with a short right/down tilt test.

The update was flashed on 2026-10-29 (firmware build `5c6c3652`). Live centering
completed at `-64,39 mg`; navigating and starting all three games produced no
observed crash, and the deferred boot-health check passed. The known INT wiring
fault remains separate from accelerometer polling. Device logs are saved in
`diagnostics/games-update-device-check.log`, with source/artifact hashes in
`diagnostics/releases/1.1.0/games-manifest.json`.
The user also confirmed that right/down tilt directions and responsiveness feel
correct on the wrist; no additional axis calibration was required.

The ten-level update was flashed on 2026-10-29 (build `b063fd49`). Device checks
confirmed selecting level 2, wrapping the selector back to level 1, live
centering on both levels and deferred boot health. The watch was returned to
the clock with level 1 selected. Logs: `diagnostics/maze-levels-device-check.log`;
manifest: `diagnostics/releases/1.1.0/maze-levels-manifest.json`.

The controls follow-up was flashed on 2026-10-29 (build `559cc740`): original
relative Snake turns with one pending turn per step, plus hold-only actions on
all final result screens. Rule/UI checks passed. A live Flappy Bird check
confirmed taps left the result visible, holding top retried, and holding bottom
returned to the menu; boot health passed. Logs:
`diagnostics/game-controls-device-check.log`; manifest:
`diagnostics/releases/1.1.0/game-controls-manifest.json`.
