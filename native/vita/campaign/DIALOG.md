# Campaign conversations

The PC collector converts installed GFF4 CONV graphs into a private DVC1
file. The graph retains TLK references, speaker and listener tags, ordered
entries and replies, active switches, visibility rules, plot and script
hooks, cut presence and animation and staging metadata. The graph file,
the DVS script file, the DVP plots and both talk tables stay outside the
application. The graph and program files share a checked directory
reader. A lookup opens one bounded span of an explicitly selected file.

Build the standalone campaign tools as described in [README.md](README.md).
Use a new output path. Run the following commands with your local paths.

```sh
"$build/dao_dialog_collect" "$game" "$private/rules.dvc"
"$build/dao_dialog_replay" "$private/rules.dvc" "$private/rules.dvs" \
  "$private/rules.dvp" "$private/rules.dvg" "$private/rules.dvi" \
  "$private/rules.dvm" "$private/rules.dva" "$private/areas" \
  "$campaign_tlk" "$core_tlk" "$area_resource"
```

The collector checks every graph before writing and reads all selected
spans back. Use the CMake options `DAO_DIALOG_REPLAY`, `DAO_DIALOG_AREA`
and `DAO_TALK_TABLES` (a list of two TLKs) alongside the script replay
options to include that area in CTest. The ordinary interaction replay
also accepts `--talk SINGLE.tlk CORE.tlk` after `--tables`.

## Calling from the game

1. Resolve the conversation name on a live object. The default is
   `area.text(area.behavior(index)->conversation)` when the row exists.
   A script may specify a different resource. Check the actor's active
   and death states before entering dialogue mode. Missing graphs return
   a null handle from `DialogBank::load`.
2. Construct a `Conversation` with the shared graph. Supply an
   `AreaContext` with the actual owner, live party, lookup callbacks,
   script bank, plot definitions, saved snapshot and mutable plot overlay
   via `livePlots`. Bind `localized` to a UTF-8 talk table lookup.
3. Pass a `DialogTurn` with a `hasText` lookup and persistent string-ID
   history to `Scripts::converse`. By default this begins at the first
   available entry. The optional `startString` selects a specific line.
   The VM evaluates scripts and plot predicates in order, including
   nested GET and SET plot events. A failed turn leaves the cursor
   unchanged. Stage a copy of the cursor if the host also needs to
   validate effects before accepting the turn.
4. Commit the returned effects once. Preserve the ordered plot changes
   with `PlotState::apply` and merge `seenLines` into persistent history.
   Resolve `actorSwitches` via `dialogActor` with inactive objects
   included. Handle object interaction changes, money changes, locals,
   the separate random float seed and queued events in the game session.
   The VM does not directly mutate world objects or saved files.
5. While the conversation is open, use `line(current())` for the entry.
   Look up its `text` with `TalkTables::find`. Use `dialogSpeaker` and
   `dialogListener` with a nearest-tag resolver. They support the owner,
   player, named followers, indexed followers and normal tags. For each
   ID in `choices()`, use `line(id).text` except for
   `Conversation::proceed`, which represents a continue operation.
6. Submit the offered reply ID with `DialogTurn::Kind::choose`. The
   `finish` operation runs the end action once if the caller exits early.

The host applies `plotGivers` to live objects and filters `floating` text
by object existence and camera proximity. Optional `autoScreenshots`
queues story capture requests for the host. Dispatch never writes to
disk. Supply `appearance` from the current actor or placeable. The
`addIn` lookup uses the host's enabled, authorization and mount states.
Without this binding scripts see a base campaign with no active add-ins.

## Validation boundary

The host replay probes every assigned graph in the requested area,
including inactive actors. It tries first and last offered replies on
both initial and saved plot bits with the first saved party. It uses
installed area placements and checks for missing coordinates when an
ordered query needs a saved party member's location. Each walk stops at
128 displayed turns. The replay reports empty or missing text references,
unsupported calls, pending signals and completed walks separately. A
missing TLK entry resolves to empty text, as in `LocString::Resolve`.
In-game script entry points, actor movement and event delivery remain
the responsibility of the host. A graph walk cannot prove that gameplay
can reach the same exchange without those systems.

Synthetic tests cover loops of silent lines, rejected choices, ordered
conditions and actions, script arguments, persistent history, a failed
turn with no partial state, nested plot events, UTF-16 string offsets
and bounds on malformed graph links. The original PC behavior is in
`CConversation.cpp`, `PlotManager.cpp`, `CCParty.cpp`, and
`ScriptCommand.cpp`. Voice, cinematic playback, facial animation,
journal rendering, quest notifications and saved game export remain
outside this component.
