# Campaign area records

The PC `dao_world_collect` target reads the local installation, including
the campaign area records and the referenced templates. Keep its output
private and outside the VPK. Render data and the static collision mesh
are separate files because multiple areas can share a layout.

The little-endian DAOWORLD v1 file has a 40-byte header followed by the
ordered object, polygon, local-variable and lock tables and a string pool.
The header includes all the counts and a CRC-32 over the whole file with
the checksum word treated as zero. The reader rejects incomplete tables,
invalid indices and files larger than 16 MiB.

Version 2 inserts a sorted table of 44-byte behavior rows immediately
before the string pool. Its length is the file size less the total v1
sections, including the header. The reader checks the remainder and
upper bound before allocating. Each row belongs to exactly one creature,
placeable or trigger by object index. An area with no behavior records
keeps the old layout. Reading and writing a v1 file preserves its bytes.
A missing row means the old file lacks that information.

Version 3 adds the team ID, character type and stealth mode to each row.
Its first 44 bytes match v2, and the three new words bring it to 56 bytes.
Missing values use the unsigned sentinel, so explicit team zero is retained.
If all three fields are absent across the area, the writer keeps v1 or v2.
The creature's selectable flag goes into the existing interactive field.

The converter applies template defaults before instance overrides.
It reads group membership and reaction flags in the same order as
`CCObject::ReadFields`. A creature's explicit `DialogResRef` replaces
the inherited `Conversation` field even when blank. It preserves spelling
for script lookups. Integer metadata also retains plot-giver, race,
rank, package, AI package and combatant fields. A missing numeric value
is represented by the unsigned sentinel. Reaction flags default to zero.

The private base-game check produced 238 areas (6 v1, 60 v2 and 172 v3)
with 6,332 creatures, 5,581 placeables and 1,454 triggers. Every creature
had a group. There were 4,341 explicit team IDs, including 40 zeros.
No character-type or stealth overrides appeared in this set. Saved party
values load separately. There were 2,313 nonempty creature dialogue references and
89 on placeables, counting repeat placements. These are authored records.
The current save, plot and activation state determine who can interact.
A separate collision pass packed 234 areas. The remaining areas include
development maps without usable navigation data.

The world tests cover all three file formats, inherited text offsets, lookup,
invalid owner kinds, duplicates, invalid flags, checksum corruption,
truncation and ambiguous arrivals. Use the [session tests](../adventure/README.md)
for script dispatch, movement and travel.
