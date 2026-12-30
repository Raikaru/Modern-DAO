#include "templates.h"

#include "area/assets.h"
#include "campaign/pages.h"
#include <array>
#include <memory>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
using campaign::detail::Pages;
constexpr unsigned dvo=0x314f5644, dvh=0x31485644, dvt=0x31545644;

void check(bool ok)
{
    if (!ok) throw std::runtime_error("BAD NEW GAME OBJECT CATALOG");
}
} // namespace

Templates::Templates(std::string file) : path(std::move(file))
{
    auto data=std::make_unique<Pages>(path);
    // Zero snapshots reserves a separate table with bounded, named
    // template records. A save-based DVO cannot be opened as new game.
    check(data->size()<=16u<<20 && data->word(0)==dvo && !data->word(4) && data->word(8)==1);
    const auto count=data->word(12);
    check(count>=2 && count<=1025);
    unsigned offset=16+count*40;
    for (unsigned i=0;i<count;++i) {
        const unsigned row=16+i*40;
        std::array<unsigned char,32> raw{};
        data->copy(row,raw.data(),raw.size());
        std::string resource;
        for (unsigned j=0;j<raw.size();++j) {
            if (raw[j]) {
                check(resource.size()==j);
                resource+=char(raw[j]);
            }
        }
        check(i ? world::resourceName(resource) : resource.empty());
        Entry entry{offset,data->word(row+32),data->word(row+36)};
        check(entry.size>=8 && entry.size<=8u<<20 && index.emplace(resource,entry).second);
        data->range(offset,entry.size);
        check(data->word(offset)==(i ? dvt : dvh));
        offset+=entry.size;
    }
    check(offset==data->size());
}

world::Bytes Templates::read(const std::string &resource) const
{
    const auto &record=index.at(resource);
    auto data=std::make_unique<Pages>(path);
    world::Bytes bytes(record.size);
    data->copy(record.offset,bytes.data(),record.size);
    check(crc32(bytes.data(),bytes.size())==record.crc);
    return bytes;
}

world::Bytes Templates::actors(const std::string &resource) const
{
    if (!hasArea(resource)) throw std::runtime_error("MISSING AREA ACTORS");
    return read(resource);
}
} // namespace dao::vita::adventure
