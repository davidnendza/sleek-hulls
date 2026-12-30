# Sleek Hulls

Water drag from the real shape of your hull. A boat with a shaped bow stops dragging like a staircase.

An SWML mod (Stormworks Mod Loader) for Stormworks.

![The same patrol boat twice, seen from below the bow. Left, what the game computes: the hull is a field of open square steps, many of them dark red. Right, with the mod: smooth slopes, mostly pale.](docs/img/drag_before_after.png)

The same boat, coloured by how hard the water pushes back on each face. Left is what the game computes, right is with
this mod. Drawn outside the game from the boat's vehicle file.

## Your boats will behave differently

Read this before you install it on a world with boats you have already tuned.

- **Boats with shaped hulls get faster.** My test patrol boat went from 14.9 to 20.4 knots on the same engines and throttle.
  The finer the bow and the more long wedges and pyramids in the hull, the bigger the gain. A hull of plain blocks and
  1x1 wedges changes little or not at all.
- **Fast boats lift out of the water sooner.** The game's own lift grows with speed. A boat that only lifted at full
  throttle before can now do it at part throttle, and an overpowered boat can leave the water. Use less throttle, add
  weight low down, or gear it down.
- **Anything tuned to the old drag may need another look:** gearing, throttle limits, speed controllers, fuel range,
  stopping distance, and how hard the boat turns at speed.
- Workshop boats and mission vehicles are affected the same way as your own.
- Planes and helicopters fly as before. A seaplane only feels it while its hull or floats are in the water.

Turn the mod off in the SWML mod list and everything is the game's own again. It never changes a vehicle or a save.

## Why the game gets it wrong

For water drag the game keeps a list of each hull's outer faces. A face can only be one of 58 fixed kinds per block:
a whole side, a quarter of a side, a 45 degree slope, or a corner.

Long wedges (1x2, 1x4) and big pyramids (2x2, 2x4, 4x4) have slopes that fit none of those kinds. So the game stores them as
plain open squares instead. In the water a long, fine bow then counts as a flight of steps: every step has a flat face
that meets the water head on, and water also reaches faces inside the hull through the gaps.

The drag formula itself is fine. It pushes back on each face by its size, by how squarely it meets the water and by the
speed. It is only fed the wrong faces.

## What the mod does

When a vehicle loads, the mod reads its parts and works out the hull's true outer skin: the real slope of every long
wedge and pyramid, outer faces only. Closed doors and hatches count as part of the skin, as they do in the game. In the
water it then hands those faces to the game's own drag formula in place of the stepped ones.

- **The formula, its numbers and its limits are the game's.** The mod has no drag or speed setting of its own.
- **Lift changes together with drag.** The game has no separate lift for hulls: each wet face gets one push straight
  along the direction it points, and drag and lift are the backward and upward parts of that push. At the same speed
  the lift is about the same as before. Boats simply reach higher speeds.
- Air drag, weight, floating, flooding and rooms are untouched.
- Each body is checked after it is measured. If the true skin does not line up with the game's own (seen on small loose
  bodies such as a dropped anchor), that body keeps the game's drag.
- Loading costs a little time: about 0.05 s for a 2,000 part boat, about 0.15 s for the biggest I tried.

On the test boat the game counted 253.5 m² of hull faces; the true skin is 184.8 m². `docs/` has the notes on how the
game builds its hull faces and how the drag walk works.

## Multiplayer and dedicated servers

Only whoever runs the physics needs it: the host, or the dedicated server. Other players can join with or without it
and see the boats move normally. Tested on a dedicated server with a player who did not have the mod.

On a dedicated server, put the zip in the server's `swml\mods` folder and add `true_hull_drag=1` under `[mods]` in its
`swml.ini`.

## Install

In the SWML launcher open the **Community** tab, find Sleek Hulls and install it, then start the game through SWML.

Or download `true_hull_drag-<version>.zip` from the [releases](https://github.com/davidnendza/sleek-hulls/releases). In
the SWML window click **Add Mods...** and pick the zip, then start the game through SWML.

Made for Stormworks v1.15.33 (and its dedicated server). On any other version it turns itself off and says so in the mod list.

## Settings

In the SWML mod list.

| Setting | Default | What it does |
|---|---|---|
| enabled | on | Use the true hull shape for water drag. |
| detail | 4 | How fine the hull is measured: 4 or 2 steps per block. 2 loads quicker and is a little rougher. |
| climb | 3 | How many blocks water may climb above a face to reach it. Keeps the inside of a hull with an open hatch out of the drag. |
| log | on | Write a line for each loaded vehicle body to `true_hull_drag.log`: the skin it measured, and the game's. |

The mod's id, file names and log are still `true_hull_drag`, its working name.

## Building

`build.bat` (needs the SWML SDK in `SWML_SDK_DIR`, CMake, Ninja and the MSVC x64 tools), then `python tools/package.py`.
`tools/make_checks.py` writes `src/checks.inc` and `src/slots.inc` from the game file. `test/` has the tests that run
without the game; the scripts that compare against a vehicle file need a reader for vehicle XML that is not in this repository.

## Licence

MIT, see `LICENSE`.
