#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dao::vita::dpl {
// Optional NAV1 section of DPL1. The area grid uses world XY and stores
// heights in sixteenths of a metre, independent of the grid's Z origin.
struct GridHeader {
    char magic[4] = {'N','A','V','1'};
    std::uint32_t count = 0, populationChecksum = 0;
    std::uint32_t columns = 0, rows = 0;
    float cell = 0, padding = 0, originX = 0, originY = 0;
};

// Runs stop at row boundaries. Keep the compressed cells resident so the
// largest outdoor maps don't need an expanded grid or a runtime allocator.
struct GridRun {
    std::uint16_t lastAndKind; // inclusive column in upper 12 bits
    std::int16_t height;
    unsigned last() const { return lastAndKind>>4; }
    unsigned kind() const { return lastAndKind&15; }
};
static_assert(sizeof(GridHeader)==36 && sizeof(GridRun)==4);

class NavigationGrid {
public:
    static constexpr unsigned limit = 4096;
    NavigationGrid() = default;
    NavigationGrid(const GridHeader &h, std::vector<GridRun> cells) : info(h), runs(std::move(cells))
    {
        if (!h.columns || h.columns>limit || !h.rows || h.rows>limit ||
            !(h.cell>=.01f && h.cell<=1.e6f && std::abs(h.padding)<=1.e6f &&
              std::abs(h.originX)<=1.e6f && std::abs(h.originY)<=1.e6f) ||
            runs.size()<h.rows || runs.size()>h.columns*h.rows)
            throw std::runtime_error("INVALID NAVIGATION GRID");
        offsets.reserve(h.rows+1);
        offsets.push_back(0);
        unsigned first = 0, count = 0;
        for (const auto &r : runs) {
            if (r.last()<first || r.last()>=h.columns || offsets.size()>h.rows)
                throw std::runtime_error("INVALID NAVIGATION RUN");
            ++count;
            first = r.last()+1;
            if (first==h.columns) {
                offsets.push_back(count);
                first = 0;
            }
        }
        if (offsets.size()!=h.rows+1) throw std::runtime_error("SHORT NAVIGATION GRID");
        info.count = count;
    }
    bool empty() const { return runs.empty(); }
    const GridHeader &header() const { return info; }
    const std::vector<GridRun> &cells() const { return runs; }

    // MovementPath::IsFree calls CircleClear with both optional flags off.
    // Blocked cells must clear both the requested circle and one cell width.
    std::optional<float> clearHeight(float x, float y, float radius) const
    {
        if (empty() || !std::isfinite(x) || !std::isfinite(y) ||
            !std::isfinite(radius) || radius<0) return {};
        const auto x0 = column(x-radius), x1 = column(x+radius);
        const auto y0 = row(y-radius), y1 = row(y+radius);
        if (x0<0 || y0<0 || x1>=int(info.columns) || y1>=int(info.rows)) return {};
        for (int j=y0; j<=y1; ++j) {
            for (int i=x0; i<=x1; ++i) {
                if (cell(i,j).kind()<7) continue;
                const float dx = (i*info.cell+info.padding+info.originX)-x;
                const float dy = (j*info.cell+info.padding+info.originY)-y;
                const float d2 = dx*dx+dy*dy;
                if (d2<=radius*radius || d2<info.cell*info.cell) return {};
            }
        }
        return cell(column(x),row(y)).height*.0625f;
    }

private:
    GridHeader info;
    std::vector<GridRun> runs;
    std::vector<std::uint32_t> offsets;

    // Grid::ColumnOfPoint and RowOfPoint round to the nearest cell centre.
    // Reject queries beyond the exported map instead of wrapping an index.
    int index(float value, float origin) const
    {
        const float f = ((value-info.padding)-origin)/info.cell+.5f;
        return f<0 ? -1 : f>=limit ? int(limit) : int(f);
    }
    int column(float x) const { return index(x,info.originX); }
    int row(float y) const { return index(y,info.originY); }
    const GridRun &cell(unsigned x, unsigned y) const
    {
        return *std::lower_bound(runs.begin()+offsets[y],runs.begin()+offsets[y+1],x,
                                [](const GridRun &r, unsigned col) { return r.last()<col; });
    }
};
} // namespace dao::vita::dpl
