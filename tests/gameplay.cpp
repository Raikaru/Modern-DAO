// This executable tests the actual reconstructed property hierarchy without starting the engine.
#include "CreaturePropertyDepletable.h"
#include "ECPrivate/Block.h"
#include "ECMemory/PoolSize.h"
#include "dao_x87.h"
#include <cstdio>
#include <cstdint>
#include <cmath>
#include <limits>
#include <memory>

#define EXPECT(expr) do { if (!(expr)) {std::printf("FAIL line %d, %s\n",__LINE__,#expr); return 1;} ++tested; } while(0)

#include "save_roundtrip.h"

int wmain(int argc, wchar_t **argv)
{
    if (argc == 2)
        return save_test::check(argv[1]);
    if (argc != 1)
    {
        std::fputs("Usage: gameplay.exe [savegame.das]\n", stderr);
        return 2;
    }

    unsigned tested = 0;
    static_assert(sizeof(long) == 4 && sizeof(wchar_t) == 2, "Windows data model");
    float sn = 0, cs = 0;
    DAO_SinCos(0.0f, &sn, &cs);
    EXPECT(sn == 0 && cs == 1);
    DAO_SinCos(1.57079632679f, &sn, &cs);
    EXPECT(std::abs(sn - 1.0f) < 0.00001f && std::abs(cs) < 0.00001f);
    EXPECT(DAO_FloatToInt(42.75f) == 42);
    EXPECT(DAO_FloatToInt(-3.75f) == -3);
    EXPECT(DAO_FloatToInt(std::numeric_limits<float>::quiet_NaN()) == INT_MIN);
    EXPECT(ECMemory::PoolSizeFits(0x7fffffffu));
    EXPECT(!ECMemory::PoolSizeFits(0x7fffffffu, 1));
    EXPECT(!ECMemory::PoolSizeFits(SIZE_MAX, 2));
    EXPECT(!ECMemory::PoolSizeFits(4096, SIZE_MAX));
    ECPrivate::Block block{};
    auto payload = ECPrivate::Block::PayloadAddress(&block);
    EXPECT(payload == reinterpret_cast<uintptr_t>(&block) + sizeof(block));
    EXPECT(ECPrivate::Block::FromPayload(block.Payload()) == &block);
    EXPECT(reinterpret_cast<uintptr_t>(block.AlignedPayload(5)) == ((payload + 31) & ~uintptr_t{31}));
#ifdef _WIN64
    constexpr uintptr_t high = 0x0000000212345678ull;
    EXPECT(reinterpret_cast<uintptr_t>(ECPrivate::Block::AlignAddress(high, 31)) == 0x0000000212345680ull);
    EXPECT(!ECMemory::PoolSizeFits(0x100000010ull));
#endif
    CreaturePropertyDepletable hp(nullptr, 0);
    CreatureProperty &stat = hp;
    EXPECT(!stat.IsModified());
    hp.SetLimits(150.0f, 0.0f);
    stat.SetBase(100.0f);
    EXPECT(stat.GetTotal() == 100.0f);
    stat.SetCurrent(140.0f);
    EXPECT(stat.GetCurrent() == 100.0f);
    stat.AddCurrent(-35.0f);
    EXPECT(stat.GetCurrent() == 65.0f);
    stat.SetModifier(-55.0f);
    EXPECT(stat.GetTotal() == 45.0f && stat.GetCurrent() == 45.0f);
    stat.AddModifier(100.0f);
    EXPECT(stat.GetTotal() == 145.0f && stat.GetCurrent() == 45.0f);
    stat.SetMinimumCurrent(10.0f);
    stat.SetCurrent(-1000.0f);
    EXPECT(stat.GetCurrent() == 10.0f);
    stat.ClearModified();
    EXPECT(!stat.IsModified());
    stat.SetRegenerationParameter(0, 12);
    EXPECT(stat.IsModified() && hp.regenerationPropertyNonCombat == 12);
    stat.SetRegenerationParameter(1, 9);
    EXPECT(hp.regenerationPropertyCombat == 9);
    stat.SetRegenerationParameter(2, 1);
    EXPECT(hp.noRegeneration);
    stat.Regenerate(1);
    EXPECT(stat.GetCurrent() == 10.0f);
    stat.ClearModified();
    std::unique_ptr<CreatureProperty> copy(stat.Clone(nullptr));
    EXPECT(copy.get()!= &stat && copy->GetCurrent() == 10.0f && !copy->IsModified());
    copy->SetCurrent(20.0f);
    EXPECT(copy->IsModified() && !stat.IsModified() && stat.GetCurrent() == 10.0f);
    EXPECT(copy->GetTotal() == 145.0f);
    // A single in-memory GFF4 property record. Use explicit wire offsets to
    // prevent pointer alignment or sizeof(native object) from defining the file.
    static_assert(sizeof(Gff4::Field) == 12 && sizeof(float) == 4, "GFF4 wire widths");
    Gff4::File file;
    Gff4::Template &schema = file.templates[0];
    CreaturePropertyDepletable::DefineSaveStruct(&schema, nullptr);
    EXPECT(schema.fieldCount == 6);
    schema.structSize = 24;
    for (auto &field : schema.fields)
    {
        switch (field.label) {
        case Gff4::FieldId::SavegameStatPropertyBase:     field.offset = 0; break;
        case Gff4::FieldId::SavegameStatPropertyModifier: field.offset = 4; break;
        case Gff4::FieldId::SavegameStatPropertyCurrent:  field.offset = 8; break;
        case Gff4::FieldId::SavegameStatPropertyComRegen: field.offset = 12; break;
        case Gff4::FieldId::SavegameStatPropertyRegen:    field.offset = 16; break;
        case Gff4::FieldId::SavegameStatPropertyIndex:    field.offset = 20; break;
        default: return 2;
        }
    }
    std::sort(schema.fields.begin(),schema.fields.end(),
              [](const Gff4::Field &a,const Gff4::Field &b) { return a.label < b.label; });
    alignas(8) char data[32]{};
    std::memset(data, 0x5a, sizeof(data));
    Gff4::Block blockData(&file, Gff4::TypeWord(0), data, sizeof(data), nullptr);
    Gff4::BlockRef ref(&blockData, 4, Gff4::TypeWord(0));
    copy->WriteToSave(&ref);
    // Explicit little-endian bit patterns for 100.f, 45.f, 20.f, 9, 12 and unchanged guards.
    const uint32_t expected[] = {0x5a5a5a5a,0x42c80000,0x42340000,0x41a00000,9,12,
                                 0x5a5a5a5a,0x5a5a5a5a};
    EXPECT(std::memcmp(data,expected,sizeof(expected)) == 0);
    CreaturePropertyDepletable restored(nullptr,0);
    restored.SetLimits(150.0f,0.0f);
    restored.ReadFromSave(&ref);
    EXPECT(restored.GetBase()==100.0f && restored.GetModifier()==45.0f);
    EXPECT(restored.GetCurrent()==20.0f && restored.GetTotal()==145.0f);
    EXPECT(restored.regenerationPropertyNonCombat==12 && restored.regenerationPropertyCombat==9);
    EXPECT(restored.IsModified());
    restored.ClearModified();
    EXPECT(!restored.IsModified());
    std::printf("GFF4 fixture payload ");
    for (int i=4;i<24;++i) std::printf("%02x",static_cast<unsigned char>(data[i]));
    std::printf("\n");
    std::printf("PASS %u checks, pointer %zu, property %zu, block %zu, current %.0f, copy %.0f\n", tested,
                sizeof(void*),sizeof(hp),sizeof(block),stat.GetCurrent(),copy->GetCurrent());
    return 0;
}
