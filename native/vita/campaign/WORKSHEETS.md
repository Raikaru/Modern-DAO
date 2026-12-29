# Campaign worksheets

Build `dao_worksheet_collect` on the host. Convert the same local
installation as the campaign module. The private pack contains game
data and must stay outside the repository and the distributed app.

```sh
"$WORK/scripts/dao_worksheet_collect" "$GAME" "$WORK/tables.dvg"
"$WORK/scripts/dao_interaction_replay" "$WORK/actions.dva" \
    "$WORK/worlds/areas" "$WORK/actors.dvi" --module "$WORK/module.dvm" \
    --plots "$WORK/plots.dvp" "$WORK/programs.dvs" --tables "$WORK/tables.dvg"
```

Set `DAO_WORKSHEET_REPLAY` to the DVG path alongside the other
[plot replay](PLOTS.md) inputs to enable the additional CTest case.

## Runtime

The independent `dao_campaign_tables` library has no dependency on the
desktop engine or converter. Attach a `Worksheets` instance to
`AreaContext::worksheets` for the dispatch lifetime. Each I/O thread
needs its own reader. The `rowIds` callback is retained for users of
the limited DVA loading hints who do not supply a DVG.

The adapter supports row and column counts, row IDs by index,
integer, prehashed integer, float, string and resource reads. The
host reads numeric cells into 32-bit words, preserving float bits
and widening byte values. The script interface accepts ASCII names
and values. Table and column identifiers are trimmed and folded
before computing the UTF-16LE CRC32. A missing table, row or column
returns the original command's default. Numeric and textual cell
types are checked. An unsupported type or malformed data fails
the dispatch.

Popup requests carry the target, input flags, message and four
localized button IDs in `AreaEffects::popups`. A host can resolve
IDs using [the talk table reader](TALK.md). The original GUI returns
one-based button indices to the target when all four cells were found.
This layer records the request. User input and callback delivery
require a UI host.

## Merge order and measurements

The collector follows [GdaStore::Load](../../../source/src/Resources/GdaStore.cpp)
for exact-name versus prefix matching and
[M2DA::MergePart](../../../source/src/Resources/M2DA.cpp) for sorted
signed row IDs. A repeated row ID keeps the first entry. Lookups use
the first part's column hashes and the corresponding field position
in later parts. Empty declarations with names keep a zero-row table.
The collector uses the shared installation reader's ordered part names.
The desktop resource manager uses its own enumeration order. A local
diagnostic in the Linux campaign's `GdaStore::BuildTable` verified the
part sequence on all three multipart worksheets, IDs 0, 205 and 283.
The 126 merged rows of table 283 produced the same 32-bit FNV-style
check value `92a3500e` in the live desktop load and an independent
reader. Reversing its two parts produced `6bd55cbe`. Other installations
may have different priorities.
Environment-specific tables, DLC and loose user overrides are outside
the base conversion.

The tested conversion selected 421 named worksheets from 427 declarations
and retained 12,029 rows, skipping 132 repeated row IDs. The converter
reopened the 1,116,832-byte file and compared all 181,182 cells. The
directory, row IDs and eight 4 KiB pages used 134,980 bytes on desktop
Linux and 123,168 bytes on ARM Linux in QEMU, excluding allocation
overhead and file-library buffers.

With this pack, both CPU replays completed 330 of 422 configured
interaction probes. They recorded 641 table operations and one popup
request in completed probes. The load event reached the initial
group hostility setup. The [startup replay](STARTUP.md) builds on
this result. These are isolated script checks. They give no
physical-device frame rate or complete gameplay result.
