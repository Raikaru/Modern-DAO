#include "trial.h"

namespace dao::vita {
namespace {
bool take(std::string_view &s, char separator)
{
    if (s.empty() || s.front()!=separator) return false;
    s.remove_prefix(1);
    return true;
}

bool number(std::string_view &s, unsigned &out, unsigned limit)
{
    const auto digit = [](char c){ return c >= '0' && c <= '9'; };
    if (s.empty() || !digit(s[0]) || (s[0]=='0' && s.size()>1 && digit(s[1]))) return false;
    out = 0;
    while (!s.empty() && digit(s[0])) {
        out = out*10 + unsigned(s[0]-'0');
        if (out>limit) return false;
        s.remove_prefix(1);
    }
    return true;
}

bool axis(std::string_view &s, float &value)
{
    if (!take(s,',')) return false;
    const bool negative = take(s,'-');
    unsigned magnitude;
    if (!number(s,magnitude,1000) || (negative && !magnitude)) return false;
    value = float(magnitude)/(negative ? -1000.f : 1000.f);
    return true;
}
} // namespace

std::optional<Trial> Trial::parse(std::string_view s)
{
    if (s.empty() || s.size() > 1400) return {};
    Trial t;
    t.checksum = crc32(s.data(),s.size());
    unsigned kernel, cadence;
    if (!number(s,t.pixels,960) || (t.pixels!=960 && t.pixels!=720 && t.pixels!=480) ||
        !take(s,' ') || !number(s,t.mib,16) || t.mib%4 ||
        !take(s,' ') || !number(s,kernel,1) ||
        !take(s,' ') || !number(s,cadence,1) ||
        !take(s,' ') || !number(s,t.limit,Population::capacity)) return {};
    t.automatic = kernel != 0;
    t.paced = cadence != 0;
    while (!s.empty()) {
        if (!take(s,' ') || t.count == maxSegments) return {};
        unsigned n;
        auto &p = t.spans[t.count++];
        auto &v = p.input;
        if (!number(s,n,maxTicks-t.length) || !n || !axis(s,v.right) ||
            !axis(s,v.forward) || !axis(s,v.lookX) || !axis(s,v.lookY) || !axis(s,v.zoom)) return {};
        t.length += n;
        p.end = t.length;
    }
    if (!t.count) return {};
    return t;
}

Input Trial::frame(unsigned tick) const
{
    if (length) {
        tick %= length;
        for (unsigned i = 0; i < count; ++i)
            if (tick < spans[i].end) return spans[i].input;
    }
    return {};
}
} // namespace dao::vita
