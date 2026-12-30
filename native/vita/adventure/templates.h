#pragma once

#include "world/area.h"
#include <map>
#include <string>

namespace dao::vita::adventure {
// A new campaign has no saved objects. Its DVO index points to one
// creation record and the original creature records for each playable
// area. Keep the directory in memory and read just the requested entry.
class Templates {
    struct Entry { unsigned offset, size, crc; };
    std::string path;
    std::map<std::string,Entry> index;
    world::Bytes read(const std::string &resource) const;
public:
    explicit Templates(std::string file);
    world::Bytes creation() const { return read({}); }
    world::Bytes actors(const std::string &resource) const;
    bool hasArea(const std::string &resource) const
    {
        return !resource.empty() && index.count(resource);
    }
};
} // namespace dao::vita::adventure
