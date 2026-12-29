# Portable talk tables

Link `dao_campaign_text` to use the reader independently of the script
interpreter or the campaign pack. The device reads local PC TLK files
directly. No translation or game text belongs in the executable.

```cpp
#include "campaign/talk.h"

dao::vita::campaign::TalkTables text;
text.add(moduleTlk);
text.add(coreTlk);
if (auto value = text.find(pin.name))
    ui.setLabel(*value);
```

The first loaded file containing the requested ID wins. Add any local
overrides first. A missing ID returns an empty optional. A present empty
string is distinct. The resulting strings are owned UTF-8. Malformed or
truncated records raise exceptions. The reader does not perform dialogue
token substitution. Keep a reader per I/O thread.

The default paged mode retains eight 4 KiB pages per file and looks up
the original hash slots using the same linear probing as
[TlkFile::FindString](../../../source/src/Resources/CTlkTable.cpp).
Pass `TalkTables::Mode::residentIndex` to `add` to retain the ID and
offset index for repeated lookups. The text stays on disk in both modes.
`cachedBytes()` reports table objects and index/tree storage. File-library
buffers, allocator overhead and returned strings are additional.
`pageReads()` counts successful page refills.

Both supplied English files use uncompressed GFF4 V0.2 tables. The
alternative Huffman path uses fields 19004 through 19008 and keeps its
sorted offsets and tree resident. Only synthetic compressed data has
been tested. Compatibility with a compressed retail variant is unverified.

## Tests

```sh
single="$GAME/modules/single player/data/talktables/singleplayer_en-us.tlk"
core="$GAME/packages/core/data/talktables/core_en-us.tlk"
cmake -S native/vita/campaign -B "$WORK/scripts" -DCMAKE_BUILD_TYPE=Release \
    "-DDAO_TALK_TABLES=$single;$core"
cmake --build "$WORK/scripts" --target dao_talk_tests --parallel 2
ctest --test-dir "$WORK/scripts" -R '^talk_' --output-on-failure
```

The local reference test compares every populated slot against the
separate PC GFF reader. On desktop Linux it matched 77,435 single-player
entries and 21,198 core entries. The two resident indexes and reader
objects took 2,177,080 bytes on the 64-bit host. These figures exclude
allocation overhead. They are independent of physical Vita performance.

Synthetic fixtures also exercise a string crossing a page boundary,
UTF-16 surrogate pairs, table precedence, a compressed string crossing
a 32-bit word, a cyclic tree, missing IDs and truncated/invalid offsets.
These cases passed on desktop Linux with and without address and undefined
behavior sanitizers and in ARM Linux QEMU. The standalone library
cross-compiled with VitaSDK.
