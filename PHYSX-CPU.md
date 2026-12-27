# Should DAO enable more CPU PhysX workers?

**Keep the current scene setting until a native Windows gameplay profile shows a bottleneck.** The x64 mixed scene took 0.402 ms per step with SDK workers disabled. Its best threaded result was 1.178 ms. This measures the physics step in a standalone program under Wine. It cannot predict Windows gameplay FPS.

[UnhobbleX](https://github.com/villevu/UnhobbleX#supported-games) is a useful reference for comparing CPU physics effects. Its [build guide](https://github.com/villevu/UnhobbleX/blob/main/DEVELOPMENT.md#build) describes a 32-bit native loader. The published support list reviewed for this test omitted Dragon Age Origins. The project targets recognized builds of installed PhysX and provides no x64 SDK for this port. No UnhobbleX code was installed, loaded, benchmarked or incorporated. Its optimizations may behave differently from NVIDIA's built-in worker option.

## Why test these workloads?

[PhysicsManager](source/src/Physics/PhysicsManager.cpp) requests software physics. [PhysicsWorld](source/src/Physics/PhysicsWorld.cpp) sets scene flags to `0x40`, which both tested SDKs define as `NX_SF_DISABLE_SCENE_MUTEX`. It leaves `NX_SF_ENABLE_MULTITHREAD` (`0x8`) and `NX_SF_SIMULATE_SEPARATE_THREAD` (`0x4`) off. [PhysicsCloth](source/src/Physics/PhysicsCloth.cpp) disables cloth collisions and removes self-collision and two-way collisions. No PhysX fluid creation call was found in the integrated game sources. The 50 extracted cloth records contain only 1,648 vertices in total and the largest has 104 vertices.

The game's update, render, streaming and general worker threads are separate from the SDK's scene workers. [DAThreadManager](source/src/Core/DAThreadManager.cpp) counts processors allowed by Windows. The [existing x86 build](scripts/link_reference.py) writes a load configuration affinity mask of 3. The second supplied game executable has no PE load configuration directory. Header metadata alone cannot establish the process affinity during a real play session. The test recorded the actual process mask and repeated with the first two allowed processors. No game file or game thread settings were changed for this experiment.

## Results in milliseconds per physics step

| Mixed scene | Workers off | 1 worker | 2 workers | 3 workers | 4 workers |
| --- | ---: | ---: | ---: | ---: | ---: |
| x64 PhysX 2.8.4, five processors visible | 0.402 | 1.178 | 1.488 | 2.009 | 6.005 |
| x64 PhysX 2.8.4, two allowed | 0.374 | 1.178 | 31.933 | 50.143 | 66.496 |
| x86 PhysX 2.8.1, five processors visible | 2.775 | 2.955 | 2.901 | 3.509 | 3.761 |
| x86 PhysX 2.8.1, two allowed | 2.585 | 2.984 | 2.899 | 2.905 | 2.816 |

On x64, the one-, eight- and 50-cloth cases also ran fastest with SDK workers off. On the two-processor x86 pass, four workers improved the one-cloth median from 2.251 to 1.223 ms and the 50-cloth median from 3.407 to 3.371 ms. Neither improvement repeated with the wider affinity or extended to the mixed scene. The very large x64 costs at two allowed processors warrant a native Windows check for scheduling effects. Comparing x86 with x64 also changes SDK version and Wine execution path, so the rows cannot isolate a 64-bit speedup.

## Protocol

* [The test program](probes/workers.cpp) uses NVIDIA's documented `internalThreadCount` and `NX_SF_ENABLE_MULTITHREAD`. The zero-worker control leaves the scene flags at the game default. Each scene checks that the requested flag took effect.
* Test configurations use one cloth, eight cloths, all 50 cloth records, and eight cloths in the largest supplied static scene by actor count. The mixed case adds 128 falling boxes at deterministic surface hits to the area's 2,041 static actors. The boxes, cloth placements and attachment of vertex zero are synthetic. The test uses the SDK's default cloth coefficients, gravity, and disabled cloth collision.
* Each trial has a fresh scene, 12 warm-up steps and 90 timed steps at a fixed simulation interval of 1/30 second. The wall clock covers `simulate`, `flushStream` and blocking `fetchResults(NX_RIGID_BODY_FINISHED, true)`. In this SDK the flag waits for the scene, including cloth. Setup, cooking, reading samples and comparing results occur outside the timer.
* Each of five rounds rotates the order of the five settings. Table entries are the median of five trial medians. Each trial uses the upper middle timing sample and the 86th ordered sample for p95. Four cases × five configurations × five rounds × 90 timed steps × two SDK targets × two affinity settings gives 36,000 timed steps.
* Test host used Wine 11.0, MSVC 19.44, an AMD EPYC 9V74 guest, five visible logical processors and a CPU time quota equivalent to four. The limited pass read back a process mask of `0x3`. A separate verification build ran on another logical processor during part of that pass. This is a shared environment, so small timing differences should be treated cautiously.

The program compares every sampled particle position with the first zero-worker run of the same case and target. In the mixed case it also records each box's center and linear and angular velocities. The cloth-only samples were identical across worker settings within each target. The mixed trials had small numerical differences with workers enabled, up to 0.000800 in a sampled scalar. The maximum groups different units and does not measure positional error alone.

[Default-affinity summary](evidence/providers/workers.csv) · [Two-processor summary](evidence/providers/two-cpus.csv) · [Per-trial results](evidence/providers/trials.csv) · [Build and run](PROVIDERS.md#build-and-exercise-both-physics-targets)

For an in-game follow-up, capture the same save, camera path, active actors, cloth counts, simulation time and frame-time distribution on native Windows. Confirm repeatable improvement in a physics-bound scene before changing the game default.
