# Linux campaign playtest

The [build and launch steps](../../native/ENGINE.md) use a separate offline profile. All save operations below were on copies of local PC saves. The Linux game is an ELF x86-64 executable with SDL2, DXVK Native, Linux PhysX 2.8.3.3 and an offline tree cache. The Windows reference is the rebuilt AMD64 port running in Wine. Both ran at 1280×800 on an isolated X11 display using Mesa software rendering. This test measures function and save compatibility. It provides no hardware frame-rate estimate.

## Manual checks

| Stage | Observation |
| --- | --- |
| Startup | The two logo clips played. The menu listed the imported quicksave and autosaves with thumbnails. |
| Exploration | Loaded an existing base campaign save in Forest Clearing. Changed the active party member, moved, switched between follow and hold, opened the area map and zoomed between third-person and tactical views. |
| Inventory | Removed and equipped armor with the mouse and dragged a consumable onto the quickbar. The tutorials advanced. |
| Combat | Paused, directed an attack and resumed. A companion used a ranged ability. Both enemies fell and XP and codex notifications appeared. |
| Persistence | Quicksaved after combat and reloaded with F9. The encounter remained complete. A 512×256 DXT1 thumbnail and readable character XML were written inside the test profile. |
| Further interactions | Examining a world object added a codex entry and raised player XP by 50. A locked chest reported insufficient skill. Gathering a plant added one backpack stack. All three consumables remained. |
| Dialogue | Approaching the ruin triggered a cinematic. A fresh profile displayed subtitles and three answers. Two different choices on separate runs advanced the conversation and updated the quest. The game wrote an illustrated story entry. |
| Area change | The party entered Elven Ruins. The game autosaved, kept records for both visited areas and let the player quicksave again. The direct Vulkan viewer independently selected the current area from this save. |

## Save round trips

In Forest Clearing, a Linux build with Clang 19 at `-O2` wrote a post-combat save. The Windows x64 build loaded and resaved it. A second Linux build at `-O3` loaded that resave from an independent profile and wrote a third save. The active party stood still during each resave.

| Compared by `dao_compare_saves` | Linux to Windows | Windows to Linux | First to last |
| --- | ---: | ---: | ---: |
| Active party members | 2 | 2 | 2 |
| Identical base stats | 55 | 55 | 55 |
| Identical quickbar entries | 7 | 7 | 7 |
| Identical backpack stacks | 1 | 1 | 1 |
| Largest position change | 0 | 0 | 0 |
| Largest quaternion change | 0 | 0 | 0 |

Area, player ID and selected character also agreed. Player XP was 52 across all three saves. The files changed between saves. The tool compares selected fields and allows unrelated simulation state to advance. Two source autosaves passed byte-for-byte digest checks. A pre-combat comparison failed on changed base stats, a post-gathering comparison failed on backpack contents and a comparison with the same file was rejected.

In Elven Ruins, the Linux and Windows x64 builds repeated the round trip with a second slot and a fresh Linux profile. The two active members, 55 base stats, seven quickbar entries, two backpack stacks, 852 player XP and both positions agreed across all three files. The largest quaternion difference was `1.69e-7` on the Linux to Windows step and zero on the return. The Linux game then let the party move into the next room and engage two enemies.

## Post-combat control with the original game

After entering the next room, the player activated Precise Striking and the party defeated both enemies. Linux saved the game at 902 XP. I loaded separate copies of that save in the Linux game, the Windows x64 port and the original 32-bit PC executable. The original ran under Wine with WineD3D at 1024×768. Each build wrote a new save without walking or fighting.

| Check | Result |
| --- | --- |
| Before loading versus each resave | The strict comparison failed on base stats in all three cases. Property 50 (`Damage_MainHand` in the local properties table) changed from 14.236842 to 12.942584. |
| Comparing the three resaves | All 56 base stats, seven quickbar entries and two backpack stacks agreed. Both party members had zero position and quaternion differences. |
| Second reload and save | Both the original game and the Windows x64 port kept the recalculated value. |
| Return to Linux | A fresh Linux profile loaded the original game's second resave. Saving, quickloading and saving again preserved all checked values. |

The original game reproduced the change, so it is expected in this specific test. The checker still reports the difference. It does not ignore damage or apply a tolerance to stats.

## Windows reference under Wine

The Windows x64 port exited intermittently at the entrance to Elven Ruins while using Wine 11, DXVK 2.6.2 and Mesa software Vulkan. Some attempts reached the end of a save. Another stopped just after loading, before a save request. A debugger located the first fault in Mesa's software Vulkan driver and a second in Wine's exception handler. These observations identify the fault locations only. They do not establish the root cause.

DXVK 3.1.1 on Windows under Wine completed three saves and two quickloads at the entrance, then exited unexpectedly in the pause menu. As a control, the same Windows x64 executable and entrance save completed load, save, quickload, save and normal exit with Wine's built-in D3D9 implementation (`WINEDLLOVERRIDES="d3d9=b"` for that invocation). Its final resave matched the DXVK resaves on all checked fields. These results are specific to the tested builds, driver and saves.

## Vulkan validation in the game

The initial campaign tests used DXVK Native 2.6.2. Enabling Vulkan validation for the game exposed depth comparison errors (`VUID-vkCmdDraw-None-06479` and the indexed equivalent) starting with the opening movies. Vulkan saw a color texture in a depth comparison binding. The direct Vulkan renderer uses different pipelines and descriptors.

With DXVK Native 3.1.1, the same Linux executable opened both logos and the menu, loaded the original game's post-combat resave, saved, quickloaded, resaved and exited normally. The loader confirmed the validation layer on the instance and device. There were no validation errors or synchronization hazards in the log. A warning remained for a fragment shader writing an unused second color output. These checks did not use a diagnostic filter.

A second run with 3.1.1 used the Elven Ruins entrance save that triggered intermittent exits in Wine. Linux completed three saves, two quickloads and a normal exit via the pause menu. Each of the three Linux outputs matched its Windows counterpart on all checked fields, including both rotations. The same shader warning appeared. There were no validation errors or synchronization hazards.

Finally, a fresh build against the 3.1.1 headers and library resumed Forest Clearing from the main menu, saved, quickloaded, resaved and exited normally. The 55 stats, seven quickbar entries, two backpack stacks and both positions agreed. The largest rotation difference between the two new files was below `7e-8`. Validation reported the unused output warning and no errors or synchronization hazards.

## Automated checks

The combined CMake configuration enabled the engine, scene, presentation, Box3D and PhysX targets plus private local fixtures. All 63 cases passed with the Vulkan validation layer and synchronization validation enabled. There were no validation IDs or synchronization hazards in the log. The 15 separate portable tests also passed. An independent build with the 3.1.1 headers and library reran the 11 applicable tests successfully. These counts overlap. CTest does not play through the campaign.

The engine tests exercise shader metadata bounds, Unicode, wide formatting, visibility callbacks, the launcher and the save comparator. The seven local video fixtures decoded 4,852 frames in total, including checks of padded frame buffers, pause and rewind. This does not establish audio support, campaign coverage or graphics performance on a physical GPU. See [current limits](../../native/ENGINE.md#coverage-and-limits).
