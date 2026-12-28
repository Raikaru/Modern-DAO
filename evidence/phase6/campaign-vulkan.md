# Offline campaign on the native Vulkan renderer

[Build and launch](../../native/ENGINE.md) · [Device source](../../native/engine/vulkan) · [Earlier DXVK Native runs](linux-game.md)

The Linux executable ran the beginning of the base campaign with interactive character creation, a controllable party, dialogue, combat and saves. The route covered one origin and two areas. The complete campaign, other origins, DLC and extended play sessions remain untested.

## Graphics path

The engine continues to evaluate game logic, animation, facial expressions, character appearance, camera state and UI layout. Its existing D3D9-style calls now reach a project-owned device in the same Linux process. The device uses the viewer’s Vulkan frame slots, queue, fences, SDL2 window and swapchain handling. It uploads geometry and textures, binds bone palettes, compiles pipeline variants and submits draws. The standalone vkd3d-shader library translates the installation’s Shader Model 2 and 3 bytecode to SPIR-V. Wine source headers provide declarations at build time.

Both the dynamic dependency list and a running process were checked. The latter mapped the project’s Vulkan library, SDL2, libvkd3d-shader, the Vulkan loader, Mesa’s software driver and the Khronos validation layer. No DXVK library, Windows D3D9 DLL or Wine runtime was mapped. The optional DXVK comparison configuration is separate.

## Reproduced interactions

* **New Game.** Start with an empty profile. The first film plays, then the test installation lacks the long campaign introduction. The Linux player logs the missing movie and advances to character creation. The movie action uses an open-ended sentinel, so the seek is bounded by the scene duration before frame conversion. The unavailable film itself remains untested.
* **Character creation.** Changing race and gender replaced the preview model. Selecting class and background equipped the model. Appearance changes updated the portrait. Both Quick Play and manual setup reached the Dalish opening. The manual route included editing the name, spending five attribute points, selecting a skill and two talents and choosing Normal difficulty. A separate preview used a female dwarf rogue.
* **Story and controls.** The Dalish film displayed with subtitles. The opening conversation rendered faces, gestures, camera cuts and selectable responses. Mouse and number keys advanced dialogue. The new character reached Forest Clearing, switched between tactical and exploration views, issued a movement command while paused, unpaused and moved. The party HUD, map, inventory, character sheet, journal, item tooltips and sustained ability indicators were visible. Activating a selected talent produced its visual effect and updated the action bar.
* **Area transition and combat.** From a separate checkpoint, approach the cave, choose a dialogue response and enter Elven Ruins. The party transitioned and autosaved. In the ruins, movement, attacks against two spiders, defeat animations, XP and codex feedback were observed. Inventory switching updated the equipped character model and statistics. The load menu showed the generated save thumbnail.
* **Shutdown.** Closing the window mid-introduction initially left cached character previews alive past graphics shutdown. A Linux cleanup step now releases them after game modes exit. Closing during the film, in the character editor and with the in-game inventory open each returned zero on the updated build.

## Draw counters

These are separate development runs with `DAO_VK_TRACE=1`, Vulkan validation and synchronization checks enabled. All rows exited normally. The skin column counts draws using a blend-index declaration. A single character can account for multiple draws. The skipped column counts missing vertex input layouts or programs. These counters cannot establish visual parity.

| Run | Resolution | Frames | Draws | Skin | Skipped |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ruins combat and quickload | 1280×800 | 1,111 | 431,948 | 40,931 | 0 |
| Forest dialogue and cave transition | 1024×768 | 1,692 | 501,848 | 62,622 | 0 |
| Manual New Game through exploration | 1280×800 | 3,879 | 347,708 | 61,280 | 0 |
| New character reload, ability and journal | 1280×800 | 609 | 293,538 | 18,579 | 0 |
| Final launcher, resume and equipment | 1280×800 | 1,941 | 133,555 | 8,610 | 0 |

No Vulkan validation errors or synchronization hazards were logged in these runs. The first two runs had compiler warnings about a vector swizzle on a scalar branch condition. Normalizing the boolean operand removed those warnings in subsequent runs. The game ran on Mesa llvmpipe on an isolated display. Software gameplay was slow and does not predict GPU frame rates.

## Save checks

The [save comparator](../../native/tests/save_compare.cpp) uses distinct files and compares active area, membership, selection, base stat bits, quickbar entries, backpack stacks and transforms. It does not compare every script variable or timed effect.

| Stationary reload | Members | Base values | Quickbar entries | Backpack stacks | Max position difference | Max quaternion difference |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Post-combat ruins | 2 | 55 | 7 | 2 | 0 | 0 |
| Forest after initial setup, two successive comparisons | 2 | 52 | 5 | 1 | 0 | 0.00000012 |

**Initial save discrepancy.** The tutorial autosave and the first manual quicksave differed in companion attributes and quickbar entries. One subsequent reload changed the companion’s stored main-hand damage from 11.3375 to 11.65. Later stationary comparisons passed. The cause of the early changes is unresolved. The comparator retained strict stat equality throughout.

## Automated checks

* The direct build passed 13 tests. The installation test compiled 209 vertex and 335 pixel programs. SPIRV-Tools validated all 879 variants, including fragment programs specialized for a single color target.
* A headless test built with both Clang 19 and GCC 14 exercised two weighted bone indices, successive poses, multiple color attachments, ARGB4444, descriptor pool rollover, stencil and scissor clipping, alpha blending, pretransformed screen coordinates and pixel readback. The screen test uses an offset viewport and leaves the last 3D vertex program bound.
* The same synthetic device test on a Tesla T4 passed at 100×64 with six submitted frames, 1,035 draws and zero skipped draws. No installation resources or saves were used. This is a correctness check. A [separate campaign benchmark](campaign-t4.md) compares direct Vulkan and DXVK Native on the T4 using saved games.
* The combined renderer, SDL2, scene, physics and comparison engine configuration passed 63 tests. The separate DXVK Native 3.1.1 comparison configuration passed 11. These suites overlap.

## Limits

The game requires a private installation, precompiled effects, supported middleware inputs and a converted vegetation cache. Audio and online services remain disabled. The renderer currently uses single-sample attachments. Fixed-function 3D rendering, legacy state blocks, hardware occlusion queries and runtime effect compilation remain outside the tested path. The tests do not establish visual equivalence across areas, drivers or hardware tiers.
