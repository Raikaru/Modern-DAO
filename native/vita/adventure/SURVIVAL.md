# Party survival and recovery checks

Use a private combat conversion with the original scripts, the Dalish
opening, both weapon sets and the appropriate combat and casting clips.
Start each recording immediately after entering the campaign with the
default female rogue chosen through the creator's automatic assignment.
Supply one or more of these files in a private directory.

| Recording | What the controls must demonstrate |
| --- | --- |
| `hero-down.inputs` | The controlled hero falls. Steer the surviving companion after the camera switches. |
| `ally-down.inputs` | Select the companion from Party and let that character fall. Steer the hero. |
| `paralyze.inputs` | Attempt to move a paralyzed party member with the stick, then keep moving through recovery. |
| `defeat.inputs` | Reach a story autosave, let the entire party fall and stop at the defeat panel. |

Use the same bounded text format as `encode_route.py`. Each record is one
gameplay tick (right and forward axes in thousandths followed by the
inspect bit), a menu button, `pause` or `attack`. Configure a desktop build
of `native/vita/area` with `BUILD_TESTING=ON`, set `DAO_AREA_ORIGIN_COMBAT`
to the matching campaign and `DAO_AREA_SURVIVAL_INPUTS` to the recording
directory. Reconfigure after adding a scenario. Build and run the tests.

```sh
cmake --build "$HOST"
ctest --test-dir "$HOST" -R '^vita_survival_' -V
```

Each test embeds its own recording in a host executable and writes local
journals under the build directory. Keep those outputs private. The game
and handheld builds do not include these fixtures.

The handover and paralysis checks reload a manual journal and compare the
selected actor and simulation digest. The defeat check confirms that saving
is blocked, uses the panel's Load action and verifies movement after loading
the last story autosave. An event error, unresolved receiver or deferred
order fails the run.

## Desktop evidence

A Linux host run with private Dalish Forest and Elven Ruins recordings
produced these results. These are simulated ticks at the fixed 30 Hz
gameplay rate. The renderer only checked scene uploads.

| Case | Ticks played | Observed result |
| --- | ---: | --- |
| Hero down | 9,206 | Control transferred at 9,107. The survivor travelled 3.506 m under stick input. |
| Companion down | 11,320 | Control transferred at 11,259. The hero travelled 1.140 m under stick input. |
| Paralysis | 6,629 | The actor stayed still for 153 movement attempts, resumed at 6,578 and travelled 0.759 m. |
| Defeat | 12,036 | The autosave at 9,588 restored control and movement. |

The recordings depend on the conversion and simulation revision. The tests
check events and state changes. Encounter timing may vary.
These runs do not establish Vita frame rate, native save compatibility or
coverage beyond the encounters exercised.

## Campaign journal replay cost

The live campaign keeps up to 24 validated programs in a least-recently-used
cache with a 512 KiB bytecode budget per open script bank. Active scripts
keep their own references when evicted. During load, the old and candidate
sessions can coexist. Container overhead, in-flight programs and execution
stacks are outside that budget. Offline tools still reopen the bank by default.

A Linux host test replayed a private 5,250-tick opening through the forest
and ruins. It used the same release build and inputs for both conditions,
changing the script bank budget between zero and 512 KiB. Each trial saved
and then loaded the journal via `Play`, checking the restored campaign digest
against the state immediately before saving. All ten restores matched with
four hostile deaths, 61 enemy attacks and no deferred orders or script errors.

| Median over five paired runs of `Play::load` | Uncached | Cached |
| --- | ---: | ---: |
| Simulation thread CPU time | 3,233 ms | 2,073 ms |
| C++ allocation requests | 2,832,215 | 2,826,156 |
| Total bytes requested | 534.0 MB | 247.6 MB |

The test alternated trial order and counted C++ scalar, array and aligned
allocations at the linker boundary. Bytes are cumulative requests and cannot
be used to infer peak RAM. No frames were rendered during replay. Vita load
times and memory use require separate hardware measurements.
