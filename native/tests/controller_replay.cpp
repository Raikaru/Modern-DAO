// Compare independent real-game controller calls against the static area.
// The caller's retry, if any, is already present as another recorded move.
// No positions or collision state carry over from one input to the next.
#include "engine/controller_record.h"
#include "physics/queries.h"
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {
using namespace dao::bench::moves;
using namespace dao::collision;

template<class T>
T number(std::string_view token)
{
    T result;
    const auto *end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("invalid number '" + std::string(token) + "'");
    return result;
}

Move parse(std::string_view line)
{
    auto field = [&]() {
        if (line.empty()) throw std::runtime_error("missing field");
        const auto comma = line.find(',');
        const auto token = line.substr(0, comma);
        line.remove_prefix(comma == line.npos ? line.size() : comma + 1);
        return token;
    };
    auto read = [&](auto &...values) {
        ((values = number<std::decay_t<decltype(values)>>(field())), ...);
    };
    if (!line.empty() && line.back() == ',') throw std::runtime_error("trailing comma");
    Move m;
    read(m.ns, m.scene, m.area, m.controller);
    const auto provider = field();
    if (provider != "box3d" && provider != "physx") throw std::runtime_error("unknown provider");
    m.boxProvider = provider == "box3d";
    read(m.kind, m.start.x, m.start.y, m.start.z, m.radius, m.height, m.extentX, m.extentY, m.extentZ,
         m.up, m.skin, m.step, m.slope, m.dx, m.dy, m.dz, m.groups, m.hasMask, m.mask, m.minDistance,
         m.sharpness, m.end.center.x, m.end.center.y, m.end.center.z, m.end.flags, m.dynamicHit,
         m.controllerHit);
    if (!line.empty() || !m.valid() || !m.scene || !m.controller)
        throw std::runtime_error("invalid controller record");
    return m;
}

Outcome replay(const World &area, const Move &m)
{
    auto cfg = ControllerSettings::campaign();
    cfg.kind = m.kind ? Kind::box : Kind::capsule;
    cfg.radius = m.radius;
    cfg.height = m.height;
    cfg.extents = {m.extentX, m.extentY, m.extentZ};
    cfg.skin = m.skin;
    cfg.step = m.step;
    cfg.slopeLimit = m.slope;
    cfg.upAxis = m.up;
    cfg.minDistance = m.minDistance;
    QueryFilter filter;
    filter.groups = m.groups;
    filter.triggers = false;
    if (m.hasMask) filter.include = m.mask;
    for (double value : {m.start.x, m.start.y, m.start.z})
        if (std::abs(value) > std::numeric_limits<float>::max())
            throw std::runtime_error("start position exceeds Box3D range");
    const Vec3 start{float(m.start.x), float(m.start.y), float(m.start.z)};
    const auto result = moveController(area, cfg, start, {m.dx, m.dy, m.dz}, filter);
    const auto p = m.sharpness < 0 ? start : result.center;
    return {{p.x, p.y, p.z}, (result.side ? 1u : 0u) | (result.ceiling ? 2u : 0u) |
                              (result.ground ? 4u : 0u)};
}

struct Summary {
    std::vector<double> errors;
    size_t same = 0, side = 0, ceiling = 0, ground = 0;
    size_t lostGround = 0, gainedGround = 0;

    void add(double distance, unsigned actual, unsigned expected)
    {
        errors.push_back(distance);
        const unsigned changed = actual ^ expected;
        same += changed == 0;
        side += !(changed & 1);
        ceiling += !(changed & 2);
        ground += !(changed & 4);
        lostGround += (changed & expected & 4) != 0;
        gainedGround += (changed & actual & 4) != 0;
    }

    void print(const char *label, const char *subset)
    {
        std::sort(errors.begin(), errors.end());
        const auto n = errors.size();
        std::cout << label << " subset=" << subset << " n=" << n;
        if (n) {
            auto percentile = [&](size_t p) { return errors[(p*n + 99)/100 - 1]; };
            auto within = [&](double d) { return std::upper_bound(errors.begin(), errors.end(), d) - errors.begin(); };
            std::cout << " p50=" << percentile(50) << " p95=" << percentile(95)
                      << " p99=" << percentile(99) << " max=" << errors.back()
                      << " within_0.001=" << within(.001) << " within_0.01=" << within(.01)
                      << " within_0.1=" << within(.1) << " over_1=" << n - within(1)
                      << " flags_equal=" << same << " side_equal=" << side
                      << " ceiling_equal=" << ceiling << " ground_equal=" << ground
                      << " lost_ground=" << lostGround << " gained_ground=" << gainedGround;
        }
        std::cout << '\n';
    }
};

struct Comparison {
    Summary all, unmarked;

    double compare(const Move &m, const Outcome &actual, const Outcome &expected)
    {
        const auto &a = actual.center;
        const auto &b = expected.center;
        const double distance = std::hypot(a.x-b.x, a.y-b.y, a.z-b.z);
        if (!std::isfinite(distance) || actual.flags > 7)
            throw std::runtime_error("invalid replay result");
        all.add(distance, actual.flags, expected.flags);
        if (!m.dynamicHit && !m.controllerHit)
            unmarked.add(distance, actual.flags, expected.flags);
        return distance;
    }

    void print(const char *label)
    {
        all.print(label, "all");
        // Other static objects created by scripts may still be involved.
        unmarked.print(label, "no_reported_moving_hit");
    }
};

std::vector<unsigned char> readArea(const char *path)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    const auto size = f.tellg();
    if (size <= 0 || size > 268435456) throw std::runtime_error("missing or oversized area");
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char *>(bytes.data()), size)) throw std::runtime_error("area read failed");
    return bytes;
}

void append(std::ostream &out, const Outcome &r, double error)
{
    out << ',' << r.center.x << ',' << r.center.y << ',' << r.center.z << ',' << r.flags << ',' << error;
}

int run(int argc, char **argv)
{
    if (argc == 3 && std::string_view(argv[1]) == "--area-id") {
        const auto bytes = readArea(argv[2]);
        std::cout << areaTag(bytes.data(), bytes.size()) << '\n';
        return 0;
    }
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " AREA.bin MOVES.csv [DETAILS.csv] [--scene N] [--controller N]"
                     " [--from-ns N] [--until-ns N]\n       " << argv[0] << " --area-id AREA.bin\n";
        return 2;
    }
    const char *output = nullptr;
    unsigned scene = 0, controller = 0;
    std::uint64_t from = 0, until = UINT64_MAX;
    int i = 3;
    if (i < argc && argv[i][0] != '-') output = argv[i++];
    for (; i < argc; i += 2) {
        if (i+1 == argc) throw std::runtime_error("missing option value");
        const std::string_view option = argv[i];
        if (option == "--scene") scene = number<unsigned>(argv[i+1]);
        else if (option == "--controller") controller = number<unsigned>(argv[i+1]);
        else if (option == "--from-ns") from = number<std::uint64_t>(argv[i+1]);
        else if (option == "--until-ns") until = number<std::uint64_t>(argv[i+1]);
        else throw std::runtime_error("unknown option " + std::string(option));
    }
    if (from >= until) throw std::runtime_error("empty time window");

    std::ifstream input(argv[2]);
    std::string line;
    auto nextLine = [&] {
        if (!std::getline(input, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    if (!nextLine() || line != header) throw std::runtime_error("missing or invalid move header");
    const auto bytes = readArea(argv[1]);
    const auto tag = areaTag(bytes.data(), bytes.size());
    const World area(Area::decode(bytes.data(), bytes.size()));
    Comparison boxLive;
#ifdef DAO_CONTROLLER_REFERENCE
    Reference reference(bytes);
    Comparison refLive, boxRef;
#endif
    std::ofstream details;
    if (output) {
        namespace fs = std::filesystem;
        if (fs::exists(output) && (fs::equivalent(argv[1], output) || fs::equivalent(argv[2], output)))
            throw std::runtime_error("details file would replace an input");
        details.exceptions(std::ios::badbit | std::ios::failbit);
        details.open(output);
        details << std::setprecision(17) << header << ",boxX,boxY,boxZ,boxFlags,boxError";
#ifdef DAO_CONTROLLER_REFERENCE
        details << ",refX,refY,refZ,refFlags,refError,boxRefError";
#endif
        details << '\n';
    }
    size_t rows = 0, other = 0, skipped = 0, dynamic = 0, controllers = 0, boxed = 0, stepZero = 0;
    size_t fromBox = 0, fromPhysx = 0;
    while (nextLine()) {
        ++rows;
        try {
            const auto m = parse(line);
            if (m.area != tag) { ++other; continue; }
            if ((scene && scene != m.scene) || (controller && controller != m.controller) ||
                m.ns < from || m.ns >= until) { ++skipped; continue; }
            dynamic += m.dynamicHit;
            controllers += m.controllerHit;
            boxed += m.kind;
            stepZero += m.step == 0;
            if (m.boxProvider) ++fromBox; else ++fromPhysx;
            const auto box = replay(area, m);
            const auto boxError = boxLive.compare(m, box, m.end);
#ifdef DAO_CONTROLLER_REFERENCE
            const auto ref = reference.replay(m);
            const auto refError = refLive.compare(m, ref, m.end);
            const auto boxRefError = boxRef.compare(m, box, ref);
#endif
            if (output) {
                details << line;
                append(details, box, boxError);
#ifdef DAO_CONTROLLER_REFERENCE
                append(details, ref, refError);
                details << ',' << boxRefError;
#endif
                details << '\n';
            }
        } catch (const std::exception &e) {
            throw std::runtime_error("row " + std::to_string(rows+1) + " " + e.what());
        }
    }
    if (!input.eof()) throw std::runtime_error("move read failed");
    if (output) details.close();
    std::cout << std::setprecision(9) << "area=" << tag << " rows=" << rows << " other_area=" << other
              << " filtered=" << skipped << " live_physx=" << fromPhysx << " live_box3d=" << fromBox
              << " boxes=" << boxed << " step_zero=" << stepZero << " dynamic_hit=" << dynamic
              << " controller_hit=" << controllers << '\n';
    if (!fromPhysx && !fromBox) throw std::runtime_error("no moves match this area and selection");
    boxLive.print("box3d_vs_live");
#ifdef DAO_CONTROLLER_REFERENCE
    refLive.print("reference_vs_live");
    boxRef.print("box3d_vs_reference");
#endif
    return 0;
}
} // namespace

int main(int argc, char **argv)
{
    try {
        return run(argc, argv);
    } catch (const std::exception &error) {
        std::cerr << "Controller replay failed. " << error.what() << '\n';
        return 1;
    }
}
