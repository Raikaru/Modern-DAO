#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dao::data {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using Word = std::uint32_t;
constexpr Word nullRef = 0xffffffffu;

// PC data is little endian. Read unaligned records without aliasing a packed
// object or assuming native pointer or wchar_t sizes.
struct View {
    const std::uint8_t *p{};
    size_t size{};

    View sub(size_t offset, size_t count) const;
    std::string ascii(size_t offset, size_t count) const;
    std::string utf16(size_t offset, size_t units) const;

    template<class T> T get(size_t offset) const
    {
        T value;
        std::memcpy(&value, sub(offset, sizeof(T)).p, sizeof(T));
        return value;
    }
    Word word(size_t offset) const { return get<Word>(offset); }
};

Bytes readFile(const fs::path &file);
std::string lower(std::string name);

// The caller supplies the installation root. Paths come from local directory
// entries only. Names inside game files are never interpreted as file paths.
class Installation {
    struct Entry {
        fs::path archive;
        uint64_t offset, size;
    };
    std::map<std::string, Entry> resources;
    void index(const fs::path &file);

public:
    explicit Installation(const fs::path &root);
    bool contains(const std::string &name) const;
    Bytes read(const std::string &name) const;
    std::vector<std::string> list(const std::string &prefix, const std::string &extension) const;
    size_t count() const { return resources.size(); }
};

class Gff {
    struct Field { Word type, offset; };
    struct Type {
        std::string tag;
        Word width;
        std::map<Word, Field> fields;
    };
    Bytes storage;
    View body;
    std::vector<Type> types;
    std::string fileType;
public:
    // Generic references in GFF4 hold a concrete type and body offset.
    // Numeric values retain their original bits, including IEEE floats.
    struct Scalar {
        Word type = nullRef, bits = 0;
        std::string text;
    };
    struct Localized {
        Word id = nullRef;
        std::string literal;  // Optional UTF-16 child converted to UTF-8.
        bool hasLiteral{};
    };
    class Record {
        const Gff &doc;
        size_t index, offset;
        const Type &type() const { return doc.types.at(index); }
        const Field &field(Word key) const;
        View listData(Word key, size_t width) const;
    public:
        Record(const Gff &doc, size_t index, size_t offset);
        std::string_view tag() const { return type().tag; }
        bool has(Word key) const { return type().fields.count(key) != 0; }
        Word kind(Word key) const { return field(key).type; }
        View raw() const { return doc.body.sub(offset, type().width); }
        template<class T> T get(Word key) const { return raw().get<T>(field(key).offset); }
        Word number(Word key) const;
        std::string text(Word key) const;
        Localized localized(Word key, size_t maxUnits = 65536) const;
        Scalar scalar(Word key) const;
        View blob(Word key) const;
        View shorts(Word key) const;
        View words(Word key) const;
        View integers(Word key) const;
        View floats(Word key) const;
        View vectors(Word key) const;
        // The UTF-16 unit limit covers the entire decoded list, including
        // repeated references to the same string.
        std::vector<std::string> strings(Word key, size_t maxEntries, size_t maxUnits) const;
        Record child(Word key) const;
        std::vector<Record> children(Word key) const;
    };

    explicit Gff(Bytes data, std::string_view expected = {});
    Gff(const Gff &) = delete;
    Gff &operator=(const Gff &) = delete;
    Record root() const { return Record(*this, 0, 0); }
    const std::string &type() const { return fileType; }
};
} // namespace dao::data
