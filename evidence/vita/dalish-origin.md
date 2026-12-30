# Dalish campaign acceptance runs

## Physical handheld

The USB test program used a fresh conversion from the PC installation
without a save file. The signed batch completed status, campaign check
and a separate photo request. The photo starts a second session. It
confirms that the first visible page contains dialogue from the selected
language tables. Images and game files stay in the owner's private storage.

The acceptance path through `6fd55bf` uses the normal controller panels,
the campaign script interpreter, the native GXM renderer and Box3D.
The test chooses a female Dalish rogue, previews a character, accepts
the recommended allocation and confirms the first available reply at
each choice. It never sets a quest flag or edits an inventory directly.

| Check | Physical result |
| --- | --- |
| Initial state | Zero imported heroes and no save snapshot |
| Creation | 21 button presses across 11 views, 9 preview draws |
| Campaign startup | 20 events and 21,170 instructions, one skipped cinematic |
| Starting character | 9 abilities, 3 quickslots, 16 items and 101 stat records |
| Forest arrival | 12 placed actor templates, 9 player draws, 22 resident draws |
| Opening dialogue | 14 script turns including one silent cut, 5 replies, 19 button presses |
| After dialogue | 17 items, 16 cumulative plot changes and 31,181 cumulative script instructions |
| Return to play | Deferred area event delivered once, 15 movement ticks, 1.069 m walked |
| Errors | Zero script, trigger, texture or undelivered event errors |

All 47 non-timing, non-memory and non-clock report fields matched the
desktop run against the same release. The displayed scene is a portable
interpretation of the campaign. The movie is skipped, and a silent camera
cue follows its original continuation instead of showing an empty page.
This check does not exercise voice playback, the full cinematic, all
dialogue branches or a complete origin.

### Resource samples

| Physical measurement | Result |
| --- | ---: |
| Read campaign files | 625.898 ms |
| Session, scripted creation, preview and first scene | 6,612.223 ms |
| Heap used after scene load | 24,896,504 bytes |
| Heap used after dialogue and movement | 25,056,248 bytes |
| Largest free heap block after movement | 96,634,352 bytes |
| Free CDRAM after movement | 80,740,352 bytes |

The three clock samples all reported ARM 333, GPU 111, bus 222 and
crossbar 111 MHz. These are sampled values. The test draws selected frames
and waits for storage, so it does not establish a peak memory figure,
a sustained frame rate or a complete hardware performance profile.

## Earlier controls

The first fresh-start hardware run created the same class and walked
6.412 m before the area lifecycle was wired up. The next run stopped
movement for dialogue but displayed an unavailable-cinematic placeholder.
The five-reply run above supersedes both for campaign acceptance.

The [earlier campaign round trip](trail-104-campaign.md) used a saved
party. A separate imported battle exercised hostile movement and attacks.
Those tests cover specific engine paths. They cannot establish a trip
from a new character to Ostagar.

## Save and reload

The physical version 6 check used the pause menu to choose the first
manual QA slot, saved, advanced the simulation, and then loaded it.
The replay matched the pre-save state. Three more movement ticks
covered 0.214 m without an event or texture failure. The journal held
45 actions in 99 bytes before file framing. The save and inspection
together took 76.721 ms and the reload took 7.917 s on this run.
The 54 non-timing, non-clock and non-memory counters matched desktop.
This was an in-app reload. A cold process restart remains unverified.

The interactive Vita application with a startup picker and separate
saves also compiled and passed a VPK integrity check. The linked test
used the QA application.

## Two-person journey on a physical Vita

The version 7 USB QA build followed the desktop recording below. The
initial 128 MiB newlib heap build timed out twice during manual restore.
The last recorded stage was after reading the journal and before the
first area finished reopening. A diagnostic build with a 192 MiB heap
and more progress checkpoints completed the same recording. The exact
peak allocation and the cause of the timeouts were not measured.

| Action | Physical Vita |
| --- | ---: |
| Initial load including creation | 7.246 s |
| Save and inspect the manual slot | 170.624 ms |
| Restore the manual slot in the Elven Ruins | 16.832 s |
| Restore the earlier autosave in Forest Clearing | 8.183 s |
| Movement after the second load | 0.214 m |

The manual journal represented 2,561 events in 593 bytes. Both restores
checked their session state. The 70 comparable report fields agreed with
desktop, including both party members and the transition. A separate run
captured Tamlen's ruins dialogue on the device.

For the cold-load check, a separate QA launch opened the prior manual
slot from the title's data directory. The save holds an initial draft
and deterministic input journal. The loader reconstructed the party and
verified the transition stamps and final state before uploading the
scene. A missing slot, a mismatched journal or no arrival fails the
capture. The resulting 960×544 PNG was byte-identical to the independent
arrival capture. This was an app restart on physical hardware. The Vita
itself stayed powered on. Both runs used the pre-combat conversion.

At arrival the handheld reported a 333 MHz CPU, 111 MHz GPU, 222 MHz bus
and 111 MHz crossbar. It had 155 MiB of kernel user memory and 79 MiB of
CDRAM free at that sample. These figures exclude the later restore peak.
The recording does not measure gameplay FPS.

## Desktop journey

A private controller recording started from the same preset, made
six reply choices in two conversations, recruited Tamlen and entered
the Elven Ruins. The player walked 235.367 m in 2,537 simulation ticks.
The companion had six equipped items, five abilities and three quickslots.
The test checked 82 heartbeat events, seven trigger entries, six exits
and 65,529 cumulative instructions. The arrival save reproduced the
party state. The earlier autosave restored both characters in the forest.
No script or trigger failed and no order was deferred. Host rendering in
this test checks submitted frames. It does not exercise the GXM device.
Autonomous enemy acquisition was still missing in this build.

## Forest wolf encounter on desktop and physical Vita

The desktop campaign check at `2b40b8d` used a fresh female Dalish rogue.
The recording started before the opening conversation. It used 21
creation inputs and then 2,768 simulation steps and 40 button presses.
The route stayed in Forest Clearing. There were no injected enemies,
plot writes, teleports or imported battle saves. The recording and data
remain private.

| Observation | Both platforms |
| --- | ---: |
| Player attack orders | 21 |
| Enemy attacks started | 17 |
| Enemy impact events | 16 |
| Successful hostile death callbacks in combat | 2 |
| Party deaths | 0 |
| Hero XP gain | 54 |
| Trigger errors, script errors, deferred orders and missing receivers | 0 |
| Journal events / encoded event bytes | 2,809 / 494 |
| Movement after restoring the earlier story autosave | 0.214 m |

The physical USB campaign check agreed with desktop on all 89 compared
fields, including the 88.863 m route, 495,099 script instructions and
1,860 companion steps. Clock readings, memory and timings were excluded
from the comparison. The handheld spent 48.589 ms saving and inspecting
the manual slot, 48.536 seconds restoring it and 10.386 seconds loading
the earlier autosave. Restore reconstructs the game from the start by
replaying recorded inputs. Its cost grows with play time.

A separate physical run stopped during combat to capture a 960×544 GXM
frame. It showed both wolves, the party, health and stamina, and target
health at 1.6 m. Foreground foliage obscured the characters at this angle.
This remains a gameplay visibility issue.

An impact event can include a miss. A win required the scripted death
and XP changes and a return to exploration. Loading the manual save
reproduced the state digest. This first conversion used the original
primary weapon meshes through one logical weapon change. Subsequent
packs include a separate alternate set for each class. Combat outcomes
and button counts can change with the available clips and order handling.
The check renders only selected frames, so its runtime provides no FPS
estimate.

## Desktop origin through Ostagar

The portable campaign on Linux completed a recorded Dalish rogue run.
The check used a privately converted PC installation, 21 creation
actions on 11 screens and 25,711 fixed simulation steps with 472 button
actions. It started without a save. Inputs were stick movements, menu
choices, interaction and attack buttons. Scripts selected areas,
waypoints, plot changes, party members and opponents. The route followed
the forest, Elven Ruins, Dalish Camp, forest, Ruins, camp and Ostagar.

| Observed result | Desktop |
| --- | ---: |
| Walking distance | 1,040.239 m |
| Joins / departures | 3 / 3 |
| Conversations / lines / replies | 21 / 192 / 77 |
| Plot changes / instructions | 139 / 6,847,763 |
| Player attack orders / enemy attacks | 166 / 319 |
| Hostile / party death events | 21 / 1 |
| XP gained | 4,980 |
| Event errors / trigger errors / deferred orders / missing receivers | 0 / 0 / 0 / 0 |
| First Ostagar tick / final tick | 25,541 / 25,711 |
| Manual / automatic journal events | 26,190 / 26,022 |

This branch recruited Tamlen, Fenarel and Merrill at different points.
It reached Duncan in the Ruins, returned to the camp, said farewell,
and spoke with Cailan and Duncan at Ostagar. The final player was alive,
alone and in exploration mode. The test recorded four silent cuts and
38 motion fallbacks. The expanded Ostagar pack rendered a subset of the
population with models for 49 of 96 placements. Dialogue text and
script outcomes do not establish cinematic, audio or animation parity.

Two independent desktop QA launches reopened the same saved campaign.
The manual load verified the original state digest and replayed the
final 170 steps. The autosave replayed two. Each accepted 0.214 m of
movement. A separate run checked all six destination checkpoints,
including two revisits. A mismatched entry stamp, truncated image and
absent image each recovered through a full replay. The input journals,
images, controller files and retail data remain private.

These tests use the portable simulation and selected rendered frames.
They provide no FPS measurement. The expanded handheld version still
times out assembling the Ruins actor models after the forest fight.
Separate hardware checks above established combat and travel on smaller
conversions. Combining those checks on the current conversion is open.

## Reproduction

Follow the [new-game conversion instructions](../../native/vita/adventure/README.md#new-dalish-game).
The local data root is separate from the application. Use the same
converter and player sources. On an existing linked station, run the
campaign check for the verified private release, verify the signed batch
with `trail-results`, and run `adventure/check.py` on the result and
reconstructed plans. A version 5 report checks the opening replies and
movement. Version 4 stops at the beginning of the first conversation.
Version 6 adds the opening save, load and movement. Version 7 uses a
private controller recording for recruitment, travel and two reloads.
Version 8 also requires a combat victory and return to exploration.
To test a cold load, build a second QA executable against the same
campaign data with `DAO_AREA_QA_RESTORE_PHOTO=ON` and the same recording.
The photo request reads the existing QA manual slot 1, while the normal
campaign check writes it. Run them in separate launches with the same
content and save revision. This mode never accesses interactive slots.
