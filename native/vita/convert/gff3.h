#pragma once

#include "data/resources.h"

// Area waypoints and creature/item templates are still PC GFF 3.2.
// Sections and all subviews refer to the caller's unmodified byte buffer.
namespace dao::vita::convert {
struct Gff3 {
    using View = data::View;
    using Record = std::map<std::string,View>;
    View records, fields, labels, values, indices, lists;

    Gff3(const data::Bytes &bytes, std::string_view signature)
    {
        const View file{bytes.data(),bytes.size()};
        if (file.ascii(0,8) != signature) throw std::runtime_error("Unexpected GFF 3.2 file type");
        const auto section = [&](size_t offset, size_t stride) {
            return file.sub(file.word(offset),stride*file.word(offset+4));
        };
        records = section(8,12);
        fields = section(16,12);
        labels = section(24,16);
        values = section(32,1);
        indices = section(40,1);
        lists = section(48,1);
    }

    Record record(data::Word index = 0) const
    {
        Record result;
        const auto row = records.sub(size_t(index)*12,12);
        const size_t first = row.word(4), count = row.word(8);
        if (count > fields.size/12) throw std::runtime_error("Invalid GFF 3.2 record");
        for (size_t i = 0; i < count; ++i) {
            const size_t id = count == 1 ? first : indices.word(first+i*4);
            const auto f = fields.sub(id*12,12);
            const auto label = labels.ascii(size_t(f.word(4))*16,16);
            result.emplace(label.substr(0,label.find('\0')),f);
        }
        return result;
    }

    std::string text(View field) const
    {
        if (field.word(0)!=10) throw std::runtime_error("Expected GFF 3.2 string");
        const size_t offset = field.word(8);
        return values.ascii(offset+4,values.word(offset));
    }
};
} // namespace dao::vita::convert
