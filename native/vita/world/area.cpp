#include "area.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace dao::vita::world {
namespace {
constexpr Word fileLimit = 16u << 20;
constexpr Word original = 1, withBehavior = 2, withTeam = 3;
constexpr std::size_t legacyRow=offsetof(Behavior,team);
static_assert(legacyRow==44 && std::is_trivially_copyable_v<Behavior>);

std::size_t behaviorWidth(const std::vector<Behavior> &rows)
{
    for (const auto &b : rows)
        if (b.team!=unknown || b.charType!=unknown || b.stealth!=unknown) return sizeof(Behavior);
    return legacyRow;
}
constexpr char signature[8] = {'D','A','O','W','O','R','L','D'};
struct Header {
    char magic[8];
    Word format, layout, objects, points, variables, locks, strings;
    Word checksum;
};
static_assert(sizeof(Header) == 40 && sizeof(float) == sizeof(Word));

void require(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? char(c + ('a'-'A')) : c;
}

bool coordinate(float f) { return std::isfinite(f) && std::abs(f) < 1.e6f; }
bool valid(Point a) { return coordinate(a.x) && coordinate(a.y) && coordinate(a.z); }

bool range(Word first, Word count, std::size_t size)
{
    return first <= size && count <= size - first;
}

Word checksum(const std::uint8_t *data, std::size_t size)
{
    // CRC-32 for detecting damaged storage or incomplete transfers.
    static constexpr auto table = [] {
        std::array<Word,256> result{};
        for (Word i = 0; i < 256; ++i) {
            Word bits = i;
            for (unsigned j = 0; j < 8; ++j)
                bits = bits & 1 ? (bits >> 1) ^ 0xedb88320u : bits >> 1;
            result[i] = bits;
        }
        return result;
    }();
    Word crc = ~Word(0);
    // Include all header fields with the checksum slot treated as zero.
    // This avoids a second file-sized buffer on the handheld.
    for (std::size_t i=0; i<size; ++i) {
        const auto value = i>=offsetof(Header,checksum) && i<sizeof(Header) ? 0u : data[i];
        crc = table[(crc ^ value) & 255] ^ (crc >> 8);
    }
    return ~crc;
}

std::uint64_t length(const Header &h)
{
    return sizeof(Header) + std::uint64_t(h.objects)*sizeof(Object) +
           std::uint64_t(h.points)*sizeof(Point) +
           std::uint64_t(h.variables)*sizeof(Variable) + std::uint64_t(h.locks)*sizeof(Lock) + h.strings;
}

// Empty and NONE are the authored no-destination values. A world-map
// destination has no waypoint. Keep it distinct from a broken area link.
std::string_view target(std::string_view s) { return equal(s,"none") ? std::string_view{} : s; }
} // namespace

bool equal(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && std::equal(a.begin(),a.end(),b.begin(),
        [](char x, char y) { return lower(x) == lower(y); });
}

bool resourceName(std::string_view name)
{
    return !name.empty() && name.size() <= 32 &&
        std::all_of(name.begin(), name.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c=='_' || c=='-';
        });
}

std::string_view Area::text(Text ref) const
{
    require(ref < strings.size() && (!ref || strings[ref-1] == 0), "Invalid world text offset");
    auto s = strings.data()+ref;
    const auto end = static_cast<const char *>(std::memchr(s,0,strings.size()-ref));
    require(end && end-s <= 65535, "Invalid world string");
    return {s,static_cast<std::size_t>(end-s)};
}

const Object *Area::unique(Type type, std::string_view tag) const
{
    if (tag.empty()) return nullptr;
    const Object *found = nullptr;
    for (const auto &o : objects)
        if (o.type == type && equal(text(o.tag),tag)) {
            if (found) return nullptr;
            found = &o;
        }
    return found;
}

const Variable *Area::variable(const Object &owner, std::string_view name) const
{
    if (!range(owner.firstVar,owner.variables,variables.size())) return nullptr;
    // Explicit area-instance overrides follow template defaults.
    for (Word i=owner.variables; i; --i) {
        const auto &v = variables[owner.firstVar+i-1];
        if (equal(text(v.name),name)) return &v;
    }
    return nullptr;
}

std::string_view Area::stringValue(const Object &o, std::string_view name) const
{
    const auto *v = variable(o,name);
    return v && (v->type == Value::text || v->type == Value::resource)
         ? text(v->data) : std::string_view{};
}

Destination Area::configuredLink(const Object &o) const
{
    if (o.type == Type::placeable)
        return {target(stringValue(o,"PLC_AT_DEST_AREA_TAG")),target(stringValue(o,"PLC_AT_DEST_TAG"))};
    if (o.type == Type::trigger)
        return {target(stringValue(o,"TRIGGER_AT_DEST_AREA_TAG")),target(stringValue(o,"TRIGGER_AT_DEST_TAG"))};
    return {};
}

const Object *Area::arrival(Destination d) const
{
    if (!d || objects.empty() || d.waypoint.empty()) return nullptr;
    const auto &root = objects.front();
    if (!equal(text(root.tag),d.area) && !equal(text(root.resource),d.area)) return nullptr;
    return unique(Type::waypoint,d.waypoint);
}

bool Area::containsXY(const Object &o, Point feet) const
{
    // Polygon vertices are offsets from the trigger origin. Test in the
    // horizontal plane only. Height and activity are separate event gates.
    if (o.type != Type::trigger || o.points < 3 || !valid(feet) ||
        !range(o.firstPoint,o.points,points.size())) return false;
    // Match CCTrigger::ContainsPoint, including its asymmetric endpoint
    // tests. Apply the area translation before crossing tests just as the
    // campaign loader does, to retain the same float rounding on an edge.
    unsigned crossings = 0;
    const auto *p = points.data()+o.firstPoint;
    for (Word i=0; i<o.points; ++i) {
        const auto &a = p[i], &b = p[i+1 == o.points ? 0 : i+1];
        const float x0=o.feet.x+a.x, y0=o.feet.y+a.y;
        const float x1=o.feet.x+b.x, y1=o.feet.y+b.y;
        if (x1 != x0) {
            const float slope=(y1-y0)/(x1-x0), yAt=y0-(x0-feet.x)*slope;
            if (yAt > feet.y) {
                if (std::abs(y1-y0)>std::abs(x1-x0))
                    crossings += (y0<=yAt && yAt<y1) || (y1<yAt && yAt<=y0);
                else
                    crossings += (x0<=feet.x && feet.x<x1) || (x1<feet.x && feet.x<=x0);
            }
        }
        if (x1 == feet.x && (y1>feet.y || y0>=feet.y)) ++crossings;
    }
    return crossings%2 != 0;
}

const Behavior *Area::behavior(unsigned index) const
{
    const auto it=std::lower_bound(behaviors.begin(),behaviors.end(),index,
        [](const Behavior &row,unsigned key) { return row.index<key; });
    return it!=behaviors.end() && it->index==index ? &*it : nullptr;
}

std::size_t Area::bytes() const
{
    return sizeof(Header)+objects.size()*sizeof(Object)+points.size()*sizeof(Point)+
           variables.size()*sizeof(Variable)+locks.size()*sizeof(Lock)+strings.size()+
           behaviors.size()*behaviorWidth(behaviors);
}

void Area::validate() const
{
    require(!objects.empty() && objects.size()<=65536 && points.size()<=262144 &&
            variables.size()<=524288 && behaviors.size()<=objects.size() &&
            !strings.empty() && strings.size()<=8u<<20 &&
            strings.front()==0 && strings.back()==0 && bytes()<=fileLimit, "World limits exceeded");
    require(resourceName(text(layout)) && resourceName(text(objects[0].resource)), "Invalid world name");
    Word previous=0;
    for (const auto &row : behaviors) {
        require(row.index>previous && row.index<objects.size() &&
                row.overrideSet<=1 && row.overrideValue<=1, "Invalid behavior record");
        const auto type=objects[row.index].type;
        require(type==Type::creature || type==Type::placeable || type==Type::trigger,
                "Unexpected behavior owner");
        if (row.charType!=unknown || row.stealth!=unknown)
            require(type==Type::creature && (row.charType==unknown || row.charType<=255) &&
                    (row.stealth==unknown || row.stealth<=255), "Invalid creature flags");
        text(row.conversation);
        previous=row.index;
    }
    Word pointCount = 0, varCount = 0, lockCount = 0;
    for (const auto &o : objects) {
        require(o.type<=Type::reverb && (o.type==Type::area)==(&o==objects.data()) &&
                valid(o.feet) && coordinate(o.yaw) && coordinate(o.interactRadius) && o.active<=1 &&
                o.firstPoint==pointCount && o.firstVar==varCount &&
                range(o.firstPoint,o.points,points.size()) &&
                range(o.firstVar,o.variables,variables.size()), "Invalid world object");
        text(o.tag); text(o.resource); text(o.script);
        if (o.lock!=unknown) {
            require(o.type==Type::placeable && o.lock==lockCount && o.lock<locks.size(),
                    "Invalid placeable lock");
            const auto &lock=locks[lockCount++];
            text(lock.keyName);
            require(lock.keyRequired<=1 && lock.autoRemoveKey<=1 && lock.isStatic<=1 &&
                    (lock.locked==unknown || lock.locked<=1), "Invalid placeable flags");
        }
        pointCount += o.points;
        varCount += o.variables;
    }
    require(points.size()==pointCount && variables.size()==varCount && locks.size()==lockCount,
            "Unowned world data");
    for (const auto &p : points) require(valid(p),"Invalid trigger point");
    for (const auto &v : variables) {
        require(v.type<=Value::object && !text(v.name).empty(),"Invalid world variable");
        if (v.type==Value::text || v.type==Value::resource) text(v.data);
        if (v.type==Value::object) require(v.data==unknown,"Live object in template");
    }
}

Bytes Area::encode() const
{
    validate();
    Header h{};
    std::memcpy(h.magic,signature,sizeof signature);
    const auto stride=behaviorWidth(behaviors);
    h.format=behaviors.empty() ? original : (stride==legacyRow ? withBehavior : withTeam);
    h.layout=layout;
    h.objects=Word(objects.size()); h.points=Word(points.size());
    h.variables=Word(variables.size()); h.locks=Word(locks.size()); h.strings=Word(strings.size());
    Bytes data(bytes());
    auto offset = sizeof(Header);
    auto append = [&](const auto &list) {
        const auto count = list.size()*sizeof(list[0]);
        if (count) std::memcpy(data.data()+offset,list.data(),count);
        offset += count;
    };
    append(objects); append(points); append(variables); append(locks);
    for (const auto &row : behaviors) {
        std::memcpy(data.data()+offset,&row,stride);
        offset+=stride;
    }
    append(strings);
    std::memcpy(data.data(),&h,sizeof h);
    h.checksum = checksum(data.data(),data.size());
    std::memcpy(data.data(),&h,sizeof h);
    return data;
}

Area Area::decode(const void *ptr, std::size_t size)
{
    require(ptr && size>=sizeof(Header) && size<=fileLimit, "Invalid world size");
    Header h;
    std::memcpy(&h,ptr,sizeof h);
    require(!std::memcmp(h.magic,signature,sizeof signature) &&
            (h.format==original || h.format==withBehavior || h.format==withTeam) &&
            length(h)<=size && h.objects<=65536 && h.points<=262144 &&
            h.variables<=524288 && h.locks<=h.objects && h.strings<=8u<<20, "Invalid world header");
    // The sparse rows lie between locks and text in versions 2 and 3.
    // Derive the count only after bounding all of the base sections.
    const auto extra=size-length(h);
    const auto stride=h.format==withTeam ? sizeof(Behavior) : legacyRow;
    require((h.format==original) == (extra==0) && extra%stride==0 &&
            extra/stride<=h.objects,"Invalid world behavior section");
    const auto *data = static_cast<const std::uint8_t *>(ptr);
    require(checksum(data,size)==h.checksum, "World checksum mismatch");
    Area area;
    area.layout = h.layout;
    auto offset = sizeof(Header);
    auto copy = [&](auto &list, Word n) {
        using T = typename std::decay_t<decltype(list)>::value_type;
        static_assert(std::is_trivially_copyable_v<T>);
        list.resize(n);
        const auto bytes = std::size_t(n)*sizeof(T);
        if (bytes) std::memcpy(list.data(),data+offset,bytes);
        offset += bytes;
    };
    copy(area.objects,h.objects); copy(area.points,h.points);
    copy(area.variables,h.variables); copy(area.locks,h.locks);
    area.behaviors.resize(extra/stride);
    for (auto &row : area.behaviors) {
        // A v2 row initializes the common prefix only. Keep the normal
        // default values for the three absent attributes.
        std::memcpy(static_cast<void *>(&row),data+offset,stride);
        offset+=stride;
    }
    copy(area.strings,h.strings);
    area.validate();
    return area;
}

Area Area::read(const std::string &dir, std::string_view name)
{
    require(resourceName(name), "Invalid world resource");
    const auto file = dir+"/"+std::string(name)+".daw";
    std::unique_ptr<std::FILE,decltype(&std::fclose)> input(std::fopen(file.c_str(),"rb"),&std::fclose);
    require(input && std::fseek(input.get(),0,SEEK_END)==0,"Cannot open world");
    const long n = std::ftell(input.get());
    require(n>=long(sizeof(Header)) && n<=long(fileLimit) && !std::fseek(input.get(),0,SEEK_SET),
            "Invalid world length");
    Bytes bytes(static_cast<std::size_t>(n));
    require(std::fread(bytes.data(),1,bytes.size(),input.get())==bytes.size() &&
            std::fgetc(input.get())==EOF && !std::ferror(input.get()),"Short world read");
    auto area = decode(bytes.data(),bytes.size());
    require(area.text(area.objects.front().resource)==name,"Wrong world file");
    return area;
}
} // namespace dao::vita::world
