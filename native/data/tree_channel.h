#pragma once

#include "protocol.h"
#include <cstdio>
#include <map>

// Native alternative to the Win32 worker channel. This uses the views in
// speedtree/decode.h, so both backends exercise the same ownership rules.
namespace dao_tree {
class Channel {
    struct StaticTree {
        bool loaded = false;
        std::array<Packet, 8> parts;
        bool load(const Byte *data, Word length);
        void lod(Packet &out, float level) const;
    };
    std::map<Word, StaticTree> trees;
    CameraState camera{};
    std::string error;
public:
    Packet Call(Request op, Word id = 0, Packet input = {});
};
} // namespace dao_tree
