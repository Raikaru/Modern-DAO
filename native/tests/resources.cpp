#include "data/dds.h"
#include "data/save.h"
#include "data/save_area.h"
#include <iostream>

namespace {
using namespace dao::data;
void expect(bool ok)
{
    if (!ok) throw std::runtime_error("Native data check failed");
}
template<class Fn> void invalid(Fn fn)
{
    try { fn(); }
    catch (const std::runtime_error &) { return; }
    catch (const std::out_of_range &) { return; }
    throw std::runtime_error("Accepted malformed test input");
}

void put(Bytes &b, size_t offset, Word value)
{
    for (int i = 0; i < 4; ++i) b.at(offset+i) = uint8_t(value >> (8*i));
}
void write(Bytes &b, size_t offset, std::string_view value)
{
    for (char c : value) b.at(offset++) = uint8_t(c);
}
View view(const Bytes &data) { return {data.data(), data.size()}; }

void area()
{
    Bytes b(104);
    write(b, 0, "ARE V3.2");
    put(b, 8, 56); put(b, 12, 1);
    put(b, 16, 68); put(b, 20, 1);
    put(b, 24, 80); put(b, 28, 1);
    put(b, 32, 96); put(b, 36, 8);
    put(b, 56, nullRef); put(b, 64, 1); put(b, 68, 10);
    write(b, 80, "Layout");
    put(b, 96, 4); write(b, 100, "Room");
    expect(areaLayout(b) == "room");
    put(b, 96, 5);
    invalid([&]{ areaLayout(b); });
    put(b, 96, 4); put(b, 72, nullRef);
    invalid([&]{ areaLayout(b); });
}

void visitedAreas()
{
    using namespace Gff4::FieldId;
    // Inline campaign placement, followed by a list of two visited areas.
    Bytes b(168);
    write(b, 0, "GFF V4.0PC  SAVEV0.1");
    put(b, 20, 3); put(b, 24, 124);
    write(b, 28, "SAVE"); put(b, 32, 2); put(b, 36, 76); put(b, 40, 8);
    write(b, 44, "MODU"); put(b, 48, 1); put(b, 52, 100); put(b, 56, 4);
    write(b, 60, "ARE1"); put(b, 64, 1); put(b, 68, 112); put(b, 72, 4);
    put(b, 76, SavegameCampaign); put(b, 80, 0x40000001);
    put(b, 88, SavegameAreaList); put(b, 92, 0xc0000002); put(b, 96, 4);
    put(b, 100, CampaignCIFEntryArea); put(b, 104, 14);
    put(b, 112, Tag); put(b, 116, 14);
    put(b, 124, 20); put(b, 128, 8);
    put(b, 132, 2); put(b, 136, 28); put(b, 140, 36);
    put(b, 144, 1); put(b, 148, 'B');
    put(b, 152, 1); put(b, 156, 'a');
    put(b, 160, 1); put(b, 164, 'b');
    auto current = [&]{ return activeArea(Gff(b, "SAVE").root()); };
    expect(current() == "b");
    put(b, 136, 36); put(b, 140, 28);
    expect(current() == "b");
    put(b, 148, 'c');
    invalid(current);
    put(b, 148, 'b'); put(b, 140, 36);
    invalid(current);
    put(b, 124, nullRef); put(b, 140, 28);
    invalid(current);
    put(b, 132, 1);
    expect(current() == "b");
}

void structure()
{
    Bytes b(68);
    write(b, 0, "GFF V4.0PC  TESTV0.1");
    put(b, 20, 1); put(b, 24, 56);
    write(b, 28, "root");
    put(b, 32, 1); put(b, 36, 44); put(b, 40, 4);
    put(b, 44, 4); put(b, 48, 14); put(b, 56, 4);
    put(b, 60, 2); put(b, 64, 0xde00d83d);
    expect(Gff(b, "TEST").root().text(4) == "\xf0\x9f\x98\x80");
    put(b, 56, nullRef);
    expect(Gff(b).root().text(4).empty());
    put(b, 56, 4); put(b, 60, nullRef);
    invalid([&]{ Gff(b).root().text(4); });
    put(b, 48, 0xa000ffffu);
    invalid([&]{ Gff(b).root().children(4); });
    put(b, 24, 55);
    invalid([&]{ Gff parsed(b); });
    invalid([&]{ view(b).sub(SIZE_MAX, 3); });
}

void texture()
{
    Bytes b(152);
    write(b, 0, "DDS ");
    put(b, 4, 124); put(b, 12, 4); put(b, 16, 4); put(b, 28, 3);
    put(b, 76, 32); put(b, 80, 4); write(b, 84, "DXT1");
    put(b, 128, 0xf800); put(b, 136, 0x07e0); put(b, 144, 0x001f);
    auto rgb = decodeDds(view(b), true);
    expect(rgb.rgba.size() == 64 && rgb.rgba[0] == 255 && rgb.rgba[1] == 0 && rgb.rgba[3] == 255);
    auto bc = textureDds(view(b), false, true, 2);
    expect(bc.levels == 2 && bc.width == 2 && bc.height == 2 && bc.rgba.size() == 16 &&
           bc.format == dao::gfx::Format::bc1 && bc.opaque && bc.rgba[0] == 0xe0);
    auto fallback = textureDds(view(b), true, false, 2);
    expect(fallback.levels == 2 && fallback.rgba.size() == 20 && fallback.rgba[17] == 255);
    b.pop_back();
    invalid([&]{ textureDds(view(b), false, true); });
    put(b, 28, 20);
    invalid([&]{ textureDds(view(b), false, true); });
    put(b, 12, 1); put(b, 16, 1); put(b, 28, 1);
    put(b, 80, 65); put(b, 84, 0); put(b, 88, 16); put(b, 92, 0xf00);
    put(b, 96, 0xf0); put(b, 100, 0xf); put(b, 104, 0xf000); put(b, 128, 0x80f2);
    expect(textureDds(view(b), true, true).rgba == Bytes({0,255,34,136}));
    put(b, 96, 0xa0);
    invalid([&]{ decodeDds(view(b), true); });
}
} // namespace

int main() try
{
    area();
    visitedAreas();
    structure();
    texture();
    std::cout << "Native data checks passed\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
