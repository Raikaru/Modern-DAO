#pragma once

#include "character.h"
#include "scene/internal.h"

namespace dao::vita::convert::animation {
using namespace Gff4::FieldId;
using data::Gff;
using glm::quat;
using glm::vec3;
using scene::require;

struct Key {
    Word time;
    vec3 position{};
    quat orientation{1,0,0,0};
};
struct Clip {
    float duration;
    std::map<std::string,std::vector<Key>> tracks;

    explicit Clip(Bytes bytes, bool requireRoot = true)
    {
        Gff file(std::move(bytes),"ANI ");
        duration = file.root().get<float>(AnimationAnimLength);
        require(duration > 0 && duration < 15,"Unsupported animation clip length");
        for (auto node : file.root().children(AnimationNodeList)) {
            const auto target = node.number(AnimationTarget);
            if (target != 2 && target != 3 && target != 4 && target != 6) continue;
            require(node.kind(AnimationNodeData) == 0x2000ffffu,"Expected animation data reference");
            const auto ref = node.get<std::array<Word,2>>(AnimationNodeData);
            require((ref[0]>>16) == 0x4000,"Invalid animation track reference");
            Gff::Record list(file,ref[0]&65535,ref[1]);
            auto &track = tracks[data::lower(node.text(AnimationNodeName))];
            for (auto item : list.children(AnimationNodeData)) {
                Key key{item.number(AnimationKeyTime)};
                if (target == 2) key.orientation = decodeRotation(item.number(AnimationKeyData0),32);
                else if (target == 3) {
                    require(item.kind(AnimationKeyData0)==2 && item.kind(AnimationKeyData1)==2 &&
                            item.kind(AnimationKeyData2)==2,"Expected a packed 48-bit quaternion");
                    key.orientation = decodeRotation48({item.get<std::uint16_t>(AnimationKeyData0),
                                                       item.get<std::uint16_t>(AnimationKeyData1),
                                                       item.get<std::uint16_t>(AnimationKeyData2)});
                }
                else if (target == 4) {
                    require(item.kind(AnimationKeyData0)==6,"Expected a packed 64-bit quaternion");
                    key.orientation = decodeRotation(item.get<std::uint64_t>(AnimationKeyData0),64);
                }
                else key.position = {item.get<float>(AnimationKeyData0),item.get<float>(AnimationKeyData1),
                                     item.get<float>(AnimationKeyData2)};
                require(track.empty() || key.time >= track.back().time,"Unsorted animation keyframes");
                track.push_back(key);
            }
        }
        if (requireRoot)
            require(tracks.count("root_rotation") && tracks.count("root_translation"),"Missing animation root tracks");
    }

    Key sample(const std::string &name, Word time, Key fallback = {}) const
    {
        const auto it = tracks.find(name);
        if (it == tracks.end() || it->second.empty()) return fallback;
        const auto &keys = it->second;
        const auto right = std::lower_bound(keys.begin(),keys.end(),time,
                                            [](const Key &k, Word t){ return k.time < t; });
        if (right == keys.end()) return keys.back();
        if (right == keys.begin() || right->time == time) return *right;
        const auto &left = *(right-1);
        const float t = float(time-left.time)/(right->time-left.time);
        return {time,glm::mix(left.position,right->position,t),
                glm::slerp(left.orientation,right->orientation,t)};
    }
};
} // namespace dao::vita::convert::animation
