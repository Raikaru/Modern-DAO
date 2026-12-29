#pragma once

#include "pack_io.h"
#include "pages.h"
#include <memory>

namespace dao::vita::campaign::binary {
// Independent records share a small offset table. The runtime materializes
// just one slot at a time. Encoding and decoding each record remain the
// responsibility of the corresponding typed pack.
constexpr unsigned maxSnapshots = 256, maxPackSize = 256u << 20;

template<class T, class Encode>
Bytes pack(unsigned magic, const std::vector<T> &saves, Encode encode)
{
    require(!saves.empty() && saves.size() <= maxSnapshots);
    std::vector<Bytes> rows;
    unsigned start = unsigned(12 + 4*saves.size());
    Writer index;
    index.number(magic);
    index.count(saves);
    index.number(start);
    for (const auto &save : saves) {
        auto &bytes = rows.emplace_back(encode(save));
        require(!bytes.empty() && bytes.size() <= maximumSize && bytes.size() <= maxPackSize - start);
        start += unsigned(bytes.size());
        index.number(start);
    }
    index.bytes.reserve(start);
    for (const auto &bytes : rows) index.bytes.insert(index.bytes.end(), bytes.begin(), bytes.end());
    return std::move(index.bytes);
}

inline Bytes unpack(unsigned magic, const std::string &path, unsigned snapshot)
{
    auto file = std::make_unique<detail::Pages>(path);
    const auto count = file->word(4);
    require(file->word(0) == magic && count <= maxSnapshots && snapshot < count &&
            file->size() <= maxPackSize && file->word(8) == 12 + 4*count);
    unsigned offset = file->word(8);
    Bytes bytes;
    for (unsigned i = 0; i < count; ++i) {
        const auto end = file->word(12 + 4*i);
        require(end > offset && end <= file->size() && end-offset <= maximumSize);
        if (i == snapshot) {
            bytes.resize(end-offset);
            file->copy(offset, bytes.data(), unsigned(bytes.size()));
        }
        offset = end;
    }
    require(offset == file->size());
    return bytes;
}
} // namespace dao::vita::campaign::binary
