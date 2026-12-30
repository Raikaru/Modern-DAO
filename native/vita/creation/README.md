# Dalish character creation

The desktop collector reads a private base campaign installation. The handheld
uses the resulting DVH1 file and the same DVG worksheets as the campaign VM.
Keep the generated files, talk tables and original resources outside the source
tree.

## Build and verify

Run from the repository root. The output path must be new. Pass the game's
locale after the output path to override the default `en-us` talk tables.

```sh
cmake -S native/vita/creation -B "$BUILD" -DBUILD_TESTING=ON
cmake --build "$BUILD"
"$BUILD/dao_creation_collect" "$GAME" "$PRIVATE/rules.dvg" "$PRIVATE/rules.dvh"
cmake -S native/vita/creation -B "$BUILD" \
    -DDAO_CREATION_TABLES="$PRIVATE/rules.dvg" \
    -DDAO_CREATION_PACK="$PRIVATE/rules.dvh" \
    -DDAO_CREATION_ITEMS="$PRIVATE/rules.dvi"
ctest --test-dir "$BUILD" -V -R '^creation_'
```

The standard tests use invented choices to check point accounting, undo,
prerequisites, names, malformed data and profile storage. The optional
installation test checks all base-campaign elf preset and voice combinations,
all allocations of five attribute points for both classes, and eligibility
against the independent script command implementation. Supplying the item
catalog also checks that four fresh parties survive DVI5 encode, decode and
re-encode without a byte changing.

## Rules

* `creation::load(tables, dvh)` combines the two legal Dalish rows of
  `background_defaults`, race and class adjustments, voice resources,
  ability trees and the original ordered elf head presets. The result owns
  the retained data. The caller may release the DVH byte array.
* `defaults(rules, gender, classId)` returns an editable draft. The UI only
  needs to store player purchases. The preview adds the automatic class,
  race and origin grants. It checks Combat Training rank, level, attribute
  and prerequisite abilities in purchase order. Recompute after every edit.
* `autofill(rules, draft)` follows the class's initial attribute allocation,
  skill list and talent list. If previous purchases preclude a recommendation,
  it takes the first remaining legal alternative. Only an explicit
  `undo(rules, draft, ability)` removes that purchase and any dependent ones.
* `finish(rules, draft, ids)` produces an independent reference for the
  completed hero. The normal session should run the installed scripts and
  commit their state through `fromCampaign`.

## Campaign handoff

Reserve distinct module, area, party and hero IDs. Supply a transaction-local
item allocator so failed selections consume no live IDs. Call `begin` before
the module entry event. It loads `default_player` with its initial item and
a shared party inventory. Construct `campaign::CreationState` from its actor
and inventory and set `state.package = initial.package`. Load intermediate
equipment with `materialize` and the nine base-game crafting recipes with
`item`. Resource names passed to these two functions exclude the extension.

The manual route sends event 59 with integers `{0, 2}` after selected
attributes and abilities. Value 1 in the second slot runs auto-leveling
again. Apply the VM's staged changes to the underlying state, including
each property write, before creating the party.

```cpp
auto result = creation::fromCampaign(rules, draft, state, committedProperties);
auto party = creation::snapshot(result);
party.hostility = startup.hostility;
party.party.front().position = arrivalPosition;
auto profile = creation::encodeProfile(result);
auto inventory = std::move(result.inventory);
```

For a fresh save, put the snapshot in the installed item replay's `saves`
vector and call `campaign::Replay::encode`. The existing DVI5 decoder
requires the installed rule catalog. Preserve older replay bytes and write
the new result separately. DVI5 retains actor identity, learned and active
abilities, ordinary, heroic and party stat inputs, computed totals and
party membership. The independent DVQ1 section carries the first name,
appearance preset, voice, class, origin, action bar and tactic preset IDs.
Restore it with `decodeProfile(rules, bytes)`. Inventory, script locals,
plot state, live effects, money changes and any world state remain owned
by the gameplay session and its save transaction.

## Verification scope

The supplied base installation yielded two classes, eighteen heads,
twelve voices, five equipment templates and nine crafting recipes in
4,595 bytes. Native Linux and ARMv7 Linux under Cortex-A9 emulation each
passed 216 identity combinations, 504 class and attribute allocations,
38,808 ability comparisons and four DVI5 party round trips. The campaign
VM's four manual default builds agreed with the reference on stat values,
ability sets and equipment. These checks cover creation and handoff only.
They do not establish device rendering quality or campaign playability.
Only Dalish elf warriors and rogues using preset heads are supported here.
