#pragma once

// Read-only PC save check. The traversal here is intentionally limited to the
// player and party stats. ImageView, TemplateView and the property methods come from
// the game. Each comparison uses a small scratch block, never the input file.
#include "Gff4/GenericListEntry.h"
#include "Gff4/ImageTable.h"
#include "Gff4/ImageView.h"
#include <array>
#include <stdexcept>

namespace save_test
{
static_assert(sizeof(Gff4::FileHeader) == 28 && sizeof(Gff4::TemplateRecord) == 16);
static_assert(sizeof(Gff4::GenericListEntry) == 8 && sizeof(Gff4::Field) == 12);

static void require(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
}

static std::vector<char> openSave(const wchar_t *path)
{
    FILE *handle = nullptr;
    require(_wfopen_s(&handle, path, L"rb") == 0, "Unable to open save for reading");
    std::unique_ptr<FILE, decltype(&std::fclose)> file(handle, &std::fclose);
    require(_fseeki64(handle, 0, SEEK_END) == 0, "Failed to seek");
    const auto length = _ftelli64(handle);
    require(length > 28 && length <= 512LL * 1024 * 1024, "Expected a PC save up to 512 MiB");
    std::vector<char> bytes(static_cast<size_t>(length));
    require(_fseeki64(handle, 0, SEEK_SET) == 0, "Failed to rewind");
    require(std::fread(bytes.data(), 1, bytes.size(), handle) == bytes.size(), "Incomplete read");
    return bytes;
}

struct Record
{
    Gff4::TemplateView view;
    const char *data;
};

class Save
{
    Gff4::ImageView image;
    const char *data;
    size_t dataBytes;

    // Range-check complete spans before passing them to the engine views.
    Gff4::TemplateView schema(unsigned index) const
    {
        const auto *header = image.data;
        require(index < header->structCount, "Unexpected template index");
        Gff4::TemplateRecord entry;
        std::memcpy(&entry, reinterpret_cast<const char *>(header) + sizeof(*header)
                   + index * sizeof(entry), sizeof(entry));
        const unsigned begin = sizeof(*header) + header->structCount * sizeof(entry);
        require(entry.fieldOffset >= 0, "Missing field table");
        const auto offset = static_cast<unsigned>(entry.fieldOffset);
        require(offset >= begin && offset <= header->dataOffset && offset % 4 == 0
                && entry.fieldCount <= (header->dataOffset - offset) / sizeof(Gff4::Field),
                "Invalid field span");
        Gff4::TemplateView result{};
        image.GetTemplateView(&result, index);
        require(result.record && result.fields, "No template view");
        return result;
    }

    const char *at(size_t offset, size_t length) const
    {
        require(offset <= dataBytes && length <= dataBytes - offset, "Invalid data span");
        return data + offset;
    }

    static unsigned word(const char *ptr)
    {
        unsigned value;
        std::memcpy(&value, ptr, sizeof(value));
        return value;
    }

    static Gff4::Field field(Record parent, unsigned label, size_t width)
    {
        auto *f = parent.view.FindFieldById(label);
        require(f && f->offset >= 0, "Missing expected field");
        const auto p = static_cast<unsigned>(f->offset);
        const unsigned size = parent.view.record->structSize;
        require(p <= size && width <= size - p, "Field outside parent");
        return *f;
    }

    Record child(Record parent, unsigned label) const
    {
        const auto f = field(parent, label, 0);
        auto view = schema(f.typeWord & 0xffff);
        const unsigned size = view.record->structSize;
        switch (f.typeWord >> 16)
        {
        case 0x4000: // inline structure
            field(parent, label, size);
            return {view, parent.data + f.offset};
        case 0x6000: // relative reference
            field(parent, label, sizeof(unsigned));
            return {view, at(word(parent.data + f.offset), size)};
        default:
            throw std::runtime_error("Expected a player structure or reference");
        }
    }

    template<class Property, unsigned payload>
    static void compare(Record input)
    {
        using namespace Gff4::FieldId;
        constexpr unsigned bytes = payload + 4;
        constexpr unsigned fieldCount = payload / 4 + 1;
        constexpr unsigned guard = 8;
        require(input.view.record->structSize == bytes && input.view.GetFieldCount() == fieldCount,
                "Unexpected property format");
        Gff4::File file;
        auto &dest = file.templates[0];
        Property::DefineSaveStruct(&dest, nullptr);
        require(dest.fieldCount == fieldCount, "Unexpected property schema");
        dest.structSize = bytes;
        std::array<bool, bytes> occupied{};
        for (auto &expected : dest.fields)
        {
            const bool index = expected.label == SavegameStatPropertyIndex;
            const unsigned width = index ? 2u : 4u;
            const auto actual = field(input, expected.label, width);
            require(actual.typeWord == expected.typeWord && actual.offset % width == 0,
                    "Incompatible property field");
            const unsigned pos = static_cast<unsigned>(actual.offset);
            require(index ? pos == payload : pos + width <= payload, "Unexpected property layout");
            for (unsigned n = pos; n < pos + width; ++n)
            {
                require(!occupied[n], "Overlapping property fields");
                occupied[n] = true;
            }
            expected.offset = actual.offset;
        }
        std::sort(dest.fields.begin(), dest.fields.end(),
                  [](const Gff4::Field &a, const Gff4::Field &b) { return a.label < b.label; });

        alignas(8) std::array<char, bytes + guard * 2> scratch;
        scratch.fill(0x5a);
        auto *body = scratch.data() + guard;
        std::memcpy(body, input.data, bytes);
        const auto original = scratch;
        Gff4::Block block(&file, Gff4::TypeWord(0), scratch.data(), sizeof(scratch), nullptr);
        Gff4::BlockRef ref(&block, guard, Gff4::TypeWord(0));
        Property value(nullptr, 0);
        value.ReadFromSave(&ref);
        require(scratch == original, "Read changed the record");
        // Invert all property words before re-encoding. The list writer
        // owns the index. It and the padding and guards must be left alone.
        for (unsigned i = 0; i < payload; ++i)
            body[i] = static_cast<char>(~static_cast<unsigned char>(body[i]));
        value.WriteToSave(&ref);
        require(scratch == original, "property round trip changed bytes");
    }

  public:
    explicit Save(std::vector<char> &bytes) : image(bytes.data(), static_cast<unsigned>(bytes.size()))
    {
        require(image.IsValid() && !std::memcmp(bytes.data(), "GFF V4.0PC  SAVEV1.1", 20),
                "Expected a PC GFF V4.0 SAVE V1.1 file");
        const auto &h = *image.data;
        require(h.dataOffset >= sizeof(h) && h.dataOffset < image.size && h.structCount > 0
                && h.structCount <= (h.dataOffset - sizeof(h)) / sizeof(Gff4::TemplateRecord),
                "Invalid save header");
        data = image.data->Data();
        dataBytes = image.size - h.dataOffset;
    }

  private:
    struct Counts
    {
        unsigned simple = 0;
        unsigned attribute = 0;
        unsigned depletable = 0;
        unsigned actors = 0;
    };

    void verifyList(Record stats, unsigned label, Counts &counts) const
    {
        const auto list = field(stats, label, sizeof(unsigned));
        require(list.typeWord == 0xa000ffffu, "Expected a generic stat list");
        const size_t pos = word(stats.data + list.offset);
        if (pos == 0xffffffffu)
            return;
        const unsigned count = word(at(pos, sizeof(unsigned)));
        const size_t first = pos + sizeof(unsigned);
        require(count <= (dataBytes - first) / sizeof(Gff4::GenericListEntry), "Invalid stat list");
        for (unsigned i = 0; i < count; ++i)
        {
            Gff4::GenericListEntry e;
            std::memcpy(&e, data + first + i * sizeof(e), sizeof(e));
            require(e.flags == 0x4000 && e.offset >= 0, "Expected a stat record");
            auto view = schema(e.type);
            const Record entry{view, at(static_cast<unsigned>(e.offset), view.record->structSize)};
            const void *tag = &view.record->templateId;
            if (!std::memcmp(tag, "SMPL", 4))
            {
                compare<CreaturePropertySimple, 4>(entry);
                ++counts.simple;
            }
            else if (!std::memcmp(tag, "ATTR", 4))
            {
                compare<CreaturePropertyAttribute, 8>(entry);
                ++counts.attribute;
            }
            else if (!std::memcmp(tag, "DPLT", 4))
            {
                compare<CreaturePropertyDepletable, 20>(entry);
                ++counts.depletable;
            }
            else
                throw std::runtime_error("Unrecognized player or party property type");
        }
    }

    void verifyActor(Record actor, Counts &counts) const
    {
        using namespace Gff4::FieldId;
        const auto stats = child(actor, SavegameCreatureStats);
        verifyList(stats, SavegameStatList, counts);
        verifyList(stats, SavegameHeroicStatList, counts);
        verifyList(stats, SavegameHeroicPartyStatList, counts);
        ++counts.actors;
    }

    void verifyParty(Record party, Counts &counts) const
    {
        const auto list = field(party, Gff4::FieldId::SavegamePartyPoolMembers, sizeof(unsigned));
        require((list.typeWord >> 16) == 0xc000u, "Expected party pool list");
        const size_t pos = word(party.data + list.offset);
        if (pos == 0xffffffffu)
            return;
        const auto view = schema(list.typeWord & 0xffffu);
        const size_t stride = view.record->structSize;
        const unsigned count = word(at(pos, sizeof(unsigned)));
        const size_t first = pos + sizeof(unsigned);
        require(stride && count <= (dataBytes - first) / stride, "Invalid party list");
        for (unsigned i = 0; i < count; ++i)
            verifyActor({view, data + first + i * stride}, counts);
    }

  public:
    void verify() const
    {
        using namespace Gff4::FieldId;
        const auto view = schema(0);
        const Record root{view, at(0, view.record->structSize)};
        const auto player = child(root, SavegamePlayerchar);
        Counts counts;
        verifyActor(child(player, SavegamePlayerCharChar), counts);
        require(counts.depletable > 0, "No depletable player properties found");
        verifyParty(child(root, SavegamePartyList), counts);

        const unsigned n = counts.simple + counts.attribute + counts.depletable;
        const unsigned bytes = counts.simple * 4 + counts.attribute * 8 + counts.depletable * 20;
        std::printf("PASS actors %u, records %u (SMPL %u, ATTR %u, DPLT %u), "
                    "%u payload bytes reconstructed, indexes, padding and guards unchanged\n",
                    counts.actors, n, counts.simple, counts.attribute, counts.depletable, bytes);
    }
};

static int check(const wchar_t *path)
{
    try
    {
        auto bytes = openSave(path);
        Save(bytes).verify();
        return 0;
    }
    catch (const std::exception &e)
    {
        std::fprintf(stderr, "Save check failed. %s\n", e.what());
        return 1;
    }
}
} // namespace save_test
