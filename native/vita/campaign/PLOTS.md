# Plot data and on-demand scripts

The [campaign module](MODULE.md) can query authored flags and sparse
saved state through the original VM. Create these private files outside
the checkout. Use the same save order as the item collector. Each
snapshot is independent.

```sh
"$WORK/scripts/dao_plot_collect" "$GAME" "$WORK/plots.dvp" "$SAVE1" "$SAVE2"
"$WORK/scripts/dao_plot_collect" --bank "$GAME" "$WORK/programs.dvs"
"$WORK/scripts/dao_interaction_replay" "$WORK/actions.dva" \
    "$WORK/worlds/areas" "$WORK/actors.dvi" --module "$WORK/module.dvm" \
    --plots "$WORK/plots.dvp" "$WORK/programs.dvs"
```

For CTest, set `DAO_PLOT_REPLAY` and `DAO_SCRIPT_BANK` to the full paths
in addition to the module replay inputs. The collector requires new
output files. Keep them out of source control, releases and test logs.

## Runtime

Decode the DVP once with `Plots::decode`. Open the DVS with
`ScriptBank bank(path)`. Supply pointers to both as `AreaContext::plots`
and `bank` for as long as the dispatch is in flight. The default
`plotSnapshot` of `~0u` selects authored defaults. Zero selects the
first save. The state model retains words for saved plots even if the
corresponding add-in is absent.

[PlotManager](../../../source/src/Game/PlotManager.cpp) stores flags
0–127 in four words. The adapter resolves a GUID or resource name and
supports plot, reward and flag metadata. It issues a nested plot event
for scripted high flags and when explicitly requested for a stored flag.
The controlled actor receives the event, and the calling object remains
in its object payload. When a controlled actor is absent the original
default result applies. A missing required script or unsupported command
fails the transaction. Stored writes, journal entries, rewards and save
updates are still outstanding.

The DVS index stays resident. A script is loaded on demand by name from
an indexed span, checked and kept alive until its caller returns. The
reader never treats a resource name as a path. The collector reopens
each span and checks every byte against the installed resource.

## Measured replay

The tested installation produced 901 plot definitions, 8,969 flags,
900 scripted plots, five save overlays and 1,872 installed programs.
The bank holds 25,647,897 bytes of bytecode. The largest single program
is 251,960 bytes. These are file sizes before runtime allocation overhead.
The aggregate stored flags set were 31 at initialization and 48, 48,
48, 53 and 61 across the five saves.

On desktop Linux and ARM Linux under QEMU, 329 of 422 configured
interaction probes completed, including 190 direct transitions with
verified arrivals and 130 map signals. The first save drives these
independent probes. The startup probes use a fresh module. The start
event requested one cutscene and one character creation preload. The
load event, which normally precedes start, still needs
[worksheet access](WORKSHEETS.md) in this configuration.
These were separate probes. Integrated new-game startup remains open.

Completed probes made 16 plot reads. None needed a nested plot program
in this sample. Synthetic tests exercise the nested execution path,
metadata, malformed inputs and missing dependencies. The VitaSDK build
checks compilation. No physical console result is inferred from it.
