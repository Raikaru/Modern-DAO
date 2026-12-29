# Campaign scripts on ARM

The [dialogue guide](DIALOG.md) covers local graph conversion,
conversation turns, script and plot effects, and recorded walkthroughs.

This library compiles [the campaign's CVirtualMachine](../../../source/src/Scripting/CVirtualMachine.cpp)
directly. The normal desktop targets retain their original compile path. The
standalone build uses the game’s stack, control flow, event call convention,
string tags and instruction limit. It omits the desktop script debugger and
uses the precise bytecode length. The target has private adapters for the
compiler declarations in the original headers, two vector operations, string
storage, the process clock and scoped resource lookup.

The [area interaction guide](INTERACTIONS.md) covers the portable world
adapter, installation-derived action tables, event handlers and replay
of configured campaign links. The [module](MODULE.md) extends this
with map and startup events. Separate guides cover [plot queries and
script streaming](PLOTS.md), [campaign worksheets](WORKSHEETS.md)
[talk table lookup](TALK.md), [new-game startup](STARTUP.md) and
[restoring a saved area, party and world map](SAVED_OBJECTS.md).

## Scripted equipment gate

[CCCreature::ForScript_CanUseItem](../../../source/src/Game/CCCreature.cpp)
looks up each property in table 107. Kind 3 dispatches an item usability
event. The converter reads the actual worksheet index, obtains the compiled
NCS resource for each of those rows, and retains restrictions in the order
found in PC item templates. The interpreter executes those programs. The
item command adapter supplies the current event, object and hero IDs, tags,
party state, race, class, known abilities and the resulting decision. A
denial stops that item’s remaining checks. An unsupported command, invalid
input or incomplete execution throws instead of silently approving an item.

The converter reads a copy of each PC save. It keeps the hero and active
party samples and recovers a missing object tag from the template resource
as CCObject does. Learned abilities are checked against the ability type
in the original rules table. Class and level use the simple-property limits
from the installation. Signed modal ability IDs use their separate saved
list. Other properties, live passive effects,
damaged items, requirements, slot and reservation checks, inventory writes
and complete save restoration are separate work.

Use a trusted, unmodified local installation. The converter and reader bound
the data, validate opcode and command support, and check stack ranges and
control transfers. They do not provide a general-purpose sandbox for unknown
scripts. **Keep all DVI packs private and outside the source checkout.** They
contain original game scripts and fields from the selected saves.

## Build and check

From the repository root, use CMake 3.22 or newer and GCC or Clang. Supply
the absolute paths to the local installation and snapshots. Choose an
empty private directory for `WORK`. The converter refuses to replace a file.

```sh
cmake -G Ninja -S native/vita/campaign -B "$WORK/host" -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/host" --parallel 2
ctest --test-dir "$WORK/host" --output-on-failure
"$WORK/host/dao_item_collect" "$GAME" "$WORK/items.dvi" "$FOREST_SAVE" "$RUINS_SAVE"
"$WORK/host/dao_item_replay" "$WORK/items.dvi" --check-base
```

For an ARM Linux build, use a separate build directory with the configured
ARMv7 CMake toolchain. Pass `-DDAO_ITEM_REPLAY="$WORK/items.dvi"` and set
`CMAKE_CROSSCOMPILING_EMULATOR` to the desired qemu-arm command list.
Set `QEMU_LD_PREFIX` to the matching ARM sysroot. The resulting CTest run
checks the same private bytes. The optional base-game expectations use the
race, class, ability and item table meanings independently of the script
implementation. Modded rules may intentionally disagree.

```sh
cmake -G Ninja -S native/vita/campaign -B "$WORK/vita" \
    -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/vita" --parallel 2
```

The standalone VitaSDK SELF runs original in-memory item and area rules.
It exits with 1 on item failure, 2 on area failure and 0 on success.
Integrating `dao_campaign_script` into the test app exposes
`dao::vita::campaign::smokeTest()`. The second entry point,
`dao::vita::campaign::interactionSmokeTest()`, uses `dao_campaign_world`.
Both tests check opposite outcomes, interpreter instruction counts and
command counts without loading game content.

## Results and limits

The private installation contained 1,872 distinct NCS resources after
archive precedence. The equipment path used all 43 property test programs
and 140 restricted item templates. The 22,105-byte [DVI3 party replay](PARTY.md)
stored five snapshots with ten active actor samples. Repeated snapshots may contain
the same characters. The test instantiates transient item IDs for the
template checks. No equipment or save is changed.

| Linux x86-64 and ARM Linux Cortex-A9 under QEMU | Tests | Allowed | Denied | Commands | VM instructions |
| --- | ---: | ---: | ---: | ---: | ---: |
| Individual rules across actor samples | 430 | 75 | 355 | 2,773 | 15,449 |
| Template restrictions with early exits | 1,400 | 95 | 1,305 | 9,085 | 51,585 |

Both targets returned the same ordered result checksums and passed 66
separate base-game expectation tests. The checksums cover outcomes and
execution counts. This is a functional comparison of the two builds.
A direct playthrough comparison to the retail campaign remains open. The
private DVI replay has no physical Vita timing result.

## Full campaign dependencies

A direct VitaSDK compile of the original VM initially stopped at MSVC's
`xmemory` header. The standalone target resolves that particular dependency.
The full [desktop engine build](../../engine/CMakeLists.txt) still selects
the x86-64 ABI and the Windows-compatible PCH. Routinely included engine
types depend on SSE. ScriptCommand.cpp also directly references desktop
world, inventory, AI, GUI and rendering services. The entire command table
cannot be linked by recompiling the interpreter alone. Additional event
adapters, resource streaming, stateful world objects, pathfinding, combat,
dialogue, journal and plot handling, the game UI, audio and persistent
saves are needed before a complete campaign can run on Vita.
