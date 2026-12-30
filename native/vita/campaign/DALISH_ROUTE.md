# Dalish return route

Use this checklist to drive the second Forest and Ruins visits and the
departure for Ostagar. It follows the installed base-game scripts, plots,
conversation graphs and area placements. The coordinates are approximate
world X and Y in metres, useful in the host trace. Walk to the named
landmarks using the sticks. Press Cross to talk, use a door or select a
response, Up or Down to move through choices and R + Cross to attack.
See the [campaign controls](../adventure/README.md#controls).

The [isolated Camp and Ostagar checks](STARTUP.md#independent-area-and-party-tests)
cover individual scripts. The route below is a test plan. Verify each
transition and save boundary on a continuous controller replay before
recording a completed run. Read the flag and node numbers as trace
markers. Dialogue row IDs are local to their graph and can differ from
the position of a visible choice.

The following shortcuts reached the departure conversation in a
development host replay with a female Dalish rogue and Merrill.
Count choices from zero and skip automatic continuations. These are
branch checks on desktop. They do not measure Vita performance.

| Conversation | Offered choices | Expected result |
| --- | --- | --- |
| Duncan in the Ruins | 0, 0, 0, 0, 0, 4 | Travel to Camp together |
| Keeper after the return | First offered replies | Dismiss Merrill and enable Paivel |
| Paivel | First offered replies | Move Duncan and the Keeper to the aravel |
| Duncan at the aravel | 2, 4, 0 | Reach the farewell conversation |

An earlier host run stopped at the request to append the final story
entry. Verify the committed story ID, outgoing transition and loaded
destination independently when testing the complete route.

## Leave Camp with Merrill

1. After the first mirror sequence, finish the opening Camp conversations
   with Fenarel and the Keeper. In `bed200cr_keeper`, completing the
   opening sets `bed200pt_keeper.0` and `bed200pt_merrill.9`.
2. To bring Fenarel, recruit him at the campfire, then speak to the
   Keeper again. Look for `bed200pt_fenarel.0` and then
   `bed200pt_keeper.1`. This opens the Keeper-approved path through
   Merrill's question about the additional companion.
3. Speak to Merrill near her aravel at (265, 202). Her departure
   reply 156 sets `bed200pt_merrill.0`, recruits her and requests
   `bed100ar_forest_clearing` at `bed100wp_after_camp` near (123, 73).
   Verify that Merrill is still in the party after the load.

## Return through the Forest

Follow the trail toward the cave. `bed100ar_forest_clearing` records
Merrill's arrival on her first return. The original encounter triggers
`bed100tr_hurlock_east` near (120, 125) and `bed100tr_hurlock_west`
near (137, 82) activate teams 1 and 2 respectively. They are separate
approaches. The trigger near the old wolf encounter at (122, 118)
can start Merrill's campfire dialogue through `bed200pt_merrill.10`.

After an encounter, the area handles team event 1019 and may start
Merrill's darkspawn conversation. Check `bed000pt_main.15` after
that exchange. Continue to the original cave exit near (64, 143) and
enter the Elven Ruins.

## Reach Duncan on the second Ruins visit

| Action | Expected script evidence |
| --- | --- |
| Enter with Merrill | `bed110ar_elven_ruins` sees `bed200pt_merrill.0`, sets `AREA_DO_ONCE_B`, activates team 10 and Duncan, and disables first-visit mirror triggers. The mirror door returns to state 1. |
| Move through the entrance passage near (8, 0) | `bed110tr_entrance_merrill` sets `bed200pt_merrill.6`. Row 5 of her dialogue sets `bed000pt_main.16`. Complete this exchange before entering the mirror chamber. |
| Return to the statue room near (−65, 0) | On this visit `bed110tr_spider_south` activates team 8. Check the three original actor records 88, 89 and 156. |
| Defeat team 8 | The last member leaving the team sends event 1019 with integer 0 equal to 8. This sets the mirror door to state 0. Opening it should leave the previously defeated Bereskarn dead. |
| Cross the threshold near (−93, 0) | `bed110tr_duncan` requires `bed000pt_main.16`. Speak to Duncan in the chamber. His second-visit graph enters at row 58 while `bed000pt_main.6` is set and the mirror is intact. |

During Duncan's conversation, watch for reply 196 setting
`bed100pt_duncan.5`. The plot handler exchanges the intact and broken
mirror placements, clears effects created by the mirror and disables
interaction. Reply 197 sets `bed100pt_duncan.1`. For the direct route,
choose to return to Camp with Duncan. The branch through response 173
ends at 174, sets `bed000pt_main.8` and requests
`bed200ar_dalish_camp` at `bed200wp_pc_camp`. The separate return-alone
branch ends at 169 and sets flag 7 instead.

## Complete the farewell

1. Finish the Keeper conversation on the return to Camp. Reply 94
   sets `bed200pt_keeper.2`, dismissing Merrill and clearing her party
   flag. Reply 97 sets `bed000pt_main.9`, which enables the conversation
   with Paivel. Check that any recruited Fenarel also leaves the active
   party when the Camp area processes the return.
2. Speak to Paivel near the children at (274, 271). His row 9 sets
   `bed200pt_paivel.5`. Its handler sets `bed000pt_main.10` and the
   main plot moves Duncan and the Keeper to their aravel waypoints.
3. Approach Duncan near (240, 247) and finish his dialogue. The
   branch at row 0 requires flag 10. Check for the Keeper's ring
   flag (`bed100pt_duncan.4`) and reply 121 setting
   `bed000pt_main.13`. If Duncan only has the short exchange at row 36,
   inspect Paivel's flag 5 and the main plot's flag 10.
4. The farewell sequence requests `bed200cs_farewell.cut`. Its completion
   callback sets `bed000pt_main.11`. The script removes the elven
   artifacts by tag and requests `pre100ar_kings_camp` at
   `prelude_start`. Confirm the original destination, the party roster
   and the first Ostagar conversation after load. A transition request
   alone does not establish that the next area ran.
