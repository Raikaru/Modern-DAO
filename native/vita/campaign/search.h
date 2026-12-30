#pragma once

#include "area.h"
#include "world/area.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace dao::vita::campaign {
struct SearchObject {
    unsigned id, types;
    std::string_view tag;
    world::Point position;
    bool active;
    std::optional<bool> alive={}, perceived={};
};

// Mirrors CCArea::GetNearestObjects for object searches. The active area
// stores objects in X order. The engine alternates both sides in pairs
// and keeps earlier hits when two squared distances are equal.
inline std::vector<unsigned> areaSearch(std::vector<SearchObject> objects,const NearestQuery &query)
{
    if (query.source==~0u) return {};
    std::stable_sort(objects.begin(),objects.end(),[](const auto &a,const auto &b) {
        return a.position.x<b.position.x;
    });
    const auto source=std::find_if(objects.begin(),objects.end(),
        [&](const auto &o) { return o.id==query.source; });
    if (source==objects.end()) return {};
    const auto origin=source->position;
    const auto count=std::max(1u,query.count);
    using Hit=std::pair<float,unsigned>;
    std::vector<Hit> hits;
    hits.reserve(std::min<std::size_t>(count,objects.size()));
    auto visit=[&](const SearchObject &o) {
        if (!(o.types&query.types)) return;
        // An explicit tag can name inactive objects. An empty filter
        // selects active objects only.
        if (query.tag.empty() ? !o.active : !world::equal(query.tag,o.tag)) return;
        if (query.relation && !query.relation(o.id)) return;
        const float x=o.position.x-origin.x, y=o.position.y-origin.y, z=o.position.z-origin.z;
        const float distance=(x*x+y*y)+z*z;
        if (hits.size()==count && distance>=hits.back().first) return;
        if (query.living) {
            if (!o.alive) throw UnsupportedScript("Missing health for area search");
            if (!*o.alive) return;
        }
        if (query.perceived) {
            if (query.seen) {
                if (!query.seen(o.id)) return;
            } else {
                if (!o.perceived) throw UnsupportedScript("Missing perception for area search");
                if (!*o.perceived) return;
            }
        }
        if (hits.size()==count) hits.pop_back();
        auto slot=std::upper_bound(hits.begin(),hits.end(),distance,
            [](float d,const Hit &h){ return d<h.first; });
        hits.insert(slot,{distance,o.id});
    };
    if (query.includeSource) visit(*source);
    const auto center=std::size_t(source-objects.begin());
    for (std::size_t n=1; n<=center || n<objects.size()-center; ++n) {
        auto upper=[&] { if (n<objects.size()-center) visit(objects[center+n]); };
        auto lower=[&] { if (n<=center) visit(objects[center-n]); };
        if (n%2) { upper(); lower(); }
        else { lower(); upper(); }
    }
    std::vector<unsigned> result;
    result.reserve(hits.size());
    for (auto h : hits) result.push_back(h.second);
    return result;
}
} // namespace dao::vita::campaign
