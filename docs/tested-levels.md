# Levels checked

What has been checked in each level, and what hasn't. The table is from 2026-12-24, for version `354c2b42`; the runs of version
1.0 are [below](#version-10).

- **This was in an emulator (Ryujinx), not on a Switch.** It shows that a level loads, draws and doesn't stop. It says
  nothing about the speed on the console.
- **How:** a script opens the level from the menu with everything unlocked, then walks, fights and presses buttons at
  random. A run takes 6 to 8 minutes, about 2 to 4 of them in the level. No level was played to its end.
- **What counts:** crashes, errors in the log, pictures taken every 20 seconds, and shaders missing from the list.
- **Shaders:** the runs found some missing. All of them were added: the shader cache of `354c2b42` has every one that any
  run below asked for.

Chapter 0 is the episode itself, 1 to 4 are its challenges, as in the menu.

| Level | TV mode | Handheld | Again with `354c2b42` | Crashes |
|---|---|---|---|---|
| 1-0 | yes | yes | - | 0 |
| 1-1 | yes | - | - | 0 |
| 1-2 | yes | - | - | 0 |
| 1-3 | yes | - | - | 0 |
| 1-4 | yes | - | - | 0 |
| 2-0 | yes | - | - | 0 |
| 2-1 | yes | - | - | 0 |
| 2-2 | yes | - | - | 0 |
| 2-3 | yes | - | - | 0 |
| 2-4 | yes | yes | - | 0 |
| 3-0 | yes | - | - | 0 |
| 3-1 | yes | yes | - | 0 |
| 3-2 | yes | - | - | 0 |
| 3-3 | yes | - | - | 0 |
| 3-4 | yes | - | - | 0 |
| 4-0 | yes | - | - | 0 |
| 4-1 | yes | - | - | 0 |
| 4-2 | yes | - | - | 0 |
| 4-3 | yes | - | - | 0 |
| 4-4 | yes | yes | - | 0 |
| 5-0 | yes | - | - | 0 |
| 5-1 | yes | yes | - | 0 |
| 5-2 | yes | - | - | 0 |
| 5-3 | yes | - | - | 0 |
| 5-4 | yes | - | - | 0 |
| 6-0 | yes | - | - | 0 |
| 6-1 | yes | yes | - | 0 |
| 6-2 | yes | - | - | 0 |
| 6-3 | yes | - | - | 0 |
| 6-4 | yes | - | - | 0 |
| 7-0 | yes | yes | - | 0 |
| 7-1 | yes | - | - | 0 |
| 7-2 | yes | - | - | 0 |
| 7-3 | yes | - | - | 0 |
| 7-4 | yes | - | - | 0 |
| 8-0 | - | yes | handheld | 0 |
| 8-1 | - | yes | - | 0 |
| 8-2 | - | yes | - | 0 |
| 8-3 | - | yes | - | 0 |
| 8-4 | - | yes | - | 0 |
| 9-0 | - | yes | handheld | 0 |
| 9-1 | - | yes | handheld | 0 |
| 9-2 | yes | yes | TV | 0 |
| 9-3 | - | yes | - | 0 |
| 9-4 | - | yes | - | 0 |
| 10-0 | - | yes | handheld | 0 |
| 10-1 | - | yes | - | 0 |
| 10-2 | - | yes | - | 0 |
| 10-3 | - | yes | - | 0 |
| 10-4 | - | yes | handheld | **1** (see below) |

"-" means not run that way. Episodes 1 to 7 ran on the builds just before `354c2b42`. That version adds more shaders, more
memory for the game and the physics check below.

## Version 1.0

2026-12-29, after the move to the newest base: 1-0 to 10-0 and 10-4, one run each in TV mode, 7 minutes a run. No crash, no error, no
missing shader. 5-0 and 8-0 ran with the render thread, now the default, the others without it. 5-0 and 9-0 ran once more
with later builds. On a Switch: two sessions in the first episode, no errors.

## Longer runs

- 40 minutes, 5 levels one after another: no errors, no leak.
- 7-0 for 15 minutes in handheld: no errors. An earlier version ran out of memory here; that is fixed (at least 60 MB free).

## The crash in 10-4

It stopped once, about 6 minutes into a run, with an earlier build. **The cause isn't known.**

- **Where:** in the game's physics, where it asks whether two bodies may touch. The pointer to one of the bodies led to
  memory the game never had.
- **It didn't come back:** 13 more runs of 10-4 went well, 6 of them on the same build.
- **Not the cause, as far as the tests show:** two threads changing the physics list at once (only the main thread does),
  a full list (at most 383 bodies, room for about 2,000), too little memory (62 MB free).
- **Not caught:** a test build checked every entry of the list at each change, in four runs of 10-4 and one each of 10-0 and
  4-4. No entry was damaged.
- **What the port does now:** it checks both bodies first. If one isn't there, the two don't touch, the game goes on, and
  the log gets both entries in lines with `[physics]` (`app/src/naughtybear_physics.cpp`). Tested by putting in bad bodies
  on purpose. This is a safety net, not a fix of the cause: a log with such a line is worth sending in.

## Still to check

- On a Switch, only episode 1 has been played so far. Nobody has finished the game.
- Episodes 1 to 7 in handheld apart from the seven levels above, and episodes 8 to 10 in TV mode apart from 9-2.
