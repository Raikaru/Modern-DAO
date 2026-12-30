#include "cache.h"
#include "layout.h"
#include "reader.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace dao::vita::texture_cache {
namespace {
constexpr unsigned block = 256 * 1024; // GXM CDRAM allocation granularity
constexpr unsigned page = 4096;
constexpr unsigned textureAlignment = 16;
constexpr unsigned maxArchive = 80 * 1024 * 1024;
constexpr int empty = -1;

unsigned rounded(unsigned bytes, unsigned alignment)
{
    return (bytes + alignment - 1) & ~(alignment - 1);
}

void checkSource(const Texture &t, unsigned size)
{
    if (t.width > 2048 || t.height > 2048 || t.offset > size || t.bytes > size - t.offset)
        throw std::runtime_error("Invalid texture archive span");
    textureBytes(t);
}

struct Entry {
    Texture tail, source, detail{};
    unsigned originalLevels, pages = 0, pins = 0;
    int position = empty, goal = empty;
    std::uint64_t lastFrame = 0;
    float priority = -1, sizeScale = 1;
    bool available = false, retiring = false, failed = false;
};
} // namespace

Prepared prepare(const std::string &path, std::uint32_t offset, const Header &h,
                 const std::vector<Texture> &textures, std::uint32_t budget,
                 const std::vector<std::uint8_t> &attached)
{
    if (path.empty() || !supportedAreaVersion(h.version) || !h.textures || h.textures > 2048 ||
        h.textures != textures.size() || offset > maxArchive || attached.size()>h.textureBytes ||
        h.textureBytes>maxArchive || h.textureBytes-attached.size()>maxArchive-offset)
        throw std::runtime_error("Invalid texture archive");
    const auto archiveBytes = h.textureBytes-unsigned(attached.size());
    const unsigned limit = std::min(budget, maxArchive) / block * block;
    if (!limit) throw std::runtime_error("Texture budget below one CDRAM block");

    std::uint64_t full = 0;
    for (const auto &t : textures) {
        checkSource(t, h.textureBytes);
        if (t.offset<archiveBytes && t.bytes>archiveBytes-t.offset)
            throw std::runtime_error("Texture crosses file boundary");
        full += rounded(t.bytes, textureAlignment);
    }
    Prepared p;
    p.path = path;
    p.textureOffset = offset;
    p.textureBytes = h.textureBytes;
    p.attachedBytes = unsigned(attached.size());
    p.budgetBytes = budget;
    p.poolBytes = full <= limit ? rounded(unsigned(full), block) : limit;
    p.originals = textures;
    p.tails.reserve(textures.size());

    // Keep the whole area when it fits. Otherwise aim for 128-pixel
    // tails while leaving at least half the pool for upgrades if possible.
    unsigned side = full <= limit ? 2048 : 128;
    for (;;) {
        p.tails.clear();
        unsigned total = 0;
        for (auto t : textures) {
            if (t.offset<archiveBytes)
                while (t.levels > 1 && std::max(t.width, t.height) > side) t = smaller(t);
            t.offset = total;
            p.tails.push_back(t);
            total += rounded(t.bytes, textureAlignment);
            if (total > limit) break;
        }
        if (full <= limit || total <= limit / 2 || side == 1) {
            if (total > limit || (full > limit && rounded(total, page) >= limit))
                throw std::runtime_error("Texture budget cannot hold resident chains");
            p.resident.resize(total);
            break;
        }
        side /= 2;
    }
    readTails(p,attached);
    return p;
}

struct Cache::Impl {
    std::uint8_t *pool;
    unsigned detailOffset, slotBit = 0;
    std::uint64_t frame = 0;
    Stats counters;
    std::vector<Entry> entries;
    std::vector<unsigned> visible, settled;
    std::vector<int> owner, planned;
    std::unique_ptr<Reader> reader;

    Impl(const Prepared &p, std::uint8_t *memory, unsigned capacity) : pool(memory)
    {
        if (!pool || !p || p.poolBytes > capacity || p.poolBytes > p.budgetBytes || p.poolBytes % block ||
            p.poolBytes > maxArchive || p.resident.empty() || p.resident.size() > p.poolBytes ||
            p.textureOffset > maxArchive || p.attachedBytes>p.textureBytes || p.textureBytes>maxArchive ||
            p.textureBytes-p.attachedBytes>maxArchive-p.textureOffset ||
            p.originals.empty() || p.originals.size() > 2048 || p.originals.size() != p.tails.size())
            throw std::runtime_error("Invalid texture pool");

        counters.budgetBytes = p.budgetBytes;
        counters.poolBytes = p.poolBytes;
        counters.tailBytes = unsigned(p.resident.size());
        detailOffset = rounded(counters.tailBytes, page);
        const unsigned available = p.poolBytes - detailOffset;
        bool canStream = false;
        entries.reserve(p.originals.size());
        for (unsigned i = 0; i < p.originals.size(); ++i) {
            const auto &tail = p.tails[i];
            auto source = p.originals[i];
            checkSource(tail, counters.tailBytes);
            checkSource(source, p.textureBytes);
            const unsigned end = p.textureBytes-p.attachedBytes;
            if (tail.offset % textureAlignment || tail.levels > source.levels ||
                (source.offset<end ? source.bytes>end-source.offset : tail.levels!=source.levels))
                throw std::runtime_error("Invalid resident mip chain");
            counters.readBytes += tail.bytes;
            // If a single image exceeds the detail pool, keep the highest
            // complete chain that fits. A partial chain never masquerades as full.
            while (source.levels > tail.levels && source.bytes > available)
                source = smaller(source);
            Entry entry{tail, source, {}, p.originals[i].levels};
            if (source.levels > tail.levels) {
                entry.pages = rounded(source.bytes, page) / page;
                // Squared projected radius approximates screen area.
                // Rank by its square root per square root of memory cost.
                entry.sizeScale = 1.f / std::sqrt(float(entry.pages));
                canStream = true;
            }
            entries.push_back(entry);
        }
        std::memcpy(pool, p.resident.data(), counters.tailBytes);
        visible.reserve(entries.size());
        if (canStream) {
            settled.reserve(entries.size());
            owner.assign(available / page, empty);
            planned.resize(owner.size());
            reader = std::make_unique<Reader>(p);
            counters.stagingBytes = transferBytes + workerStackBytes;
        }
    }

    void release(Entry &e)
    {
        std::fill_n(owner.begin() + e.position, e.pages, empty);
        e.position = empty;
        e.available = false;
    }

    void collect()
    {
        if (!counters.pending || !reader->ready()) return;
        for (unsigned i = 0; i < counters.pending; ++i) {
            const auto &job = reader->batch.jobs[i];
            auto &e = entries[job.id];
            if (job.success) {
                e.available = true;
                ++counters.loads;
                counters.readBytes += job.source.bytes;
            } else {
                // A damaged file cannot replace valid resident mips.
                release(e);
                e.failed = true;
                ++counters.errors;
            }
        }
        counters.pending = 0;
    }

    // Find a contiguous run of pages. A higher-ranked reservation cannot
    // move. Prefer vacancies, then old invisible data, then visible data.
    // This also permits a large chain to reclaim a fragmented pool.
    int placement(unsigned pages) const
    {
        auto cost = [&](unsigned index) {
            const auto id = owner[index];
            if (id == empty) return 0u;
            const auto &e = entries[id];
            const auto age = std::min<std::uint64_t>(frame - e.lastFrame, 60);
            return 1u + unsigned(60 - age) + (e.pins ? 128u : 0u) + (e.priority >= 0 ? 1024u : 0u);
        };
        unsigned bestCost = ~0u, total = 0, span = 0;
        int best = empty;
        for (unsigned i = 0; i < owner.size(); ++i) {
            if (planned[i] != empty) {
                total = span = 0;
                continue;
            }
            total += cost(i);
            if (++span < pages) continue;
            const unsigned start = i + 1 - pages;
            if (total < bestCost) {
                best = int(start);
                bestCost = total;
                if (!total) break;
            }
            total -= cost(start);
        }
        return best;
    }

    void schedule()
    {
        if (!reader || counters.pending) return;
        // Keep resident chains until a new material's priority is at least
        // 50% higher. This limits churn as nearby objects trade places.
        std::sort(visible.begin(), visible.end(), [&](unsigned a, unsigned b) {
            const auto score = [](const Entry &e) { return e.priority * (e.available ? 1.5f : 1.f); };
            const float x = score(entries[a]), y = score(entries[b]);
            return x == y ? a < b : x > y;
        });
        if (visible == settled) return;
        settled.clear();
        std::fill(planned.begin(), planned.end(), empty);
        for (auto &e : entries) {
            e.retiring = false;
            e.goal = empty;
        }
        unsigned requests = 0, bytes = 0, remaining = unsigned(owner.size());
        for (const auto id : visible) {
            auto &e = entries[id];
            if (!e.pages || e.pages > remaining || e.failed) continue;
            if (e.available) {
                const auto first = planned.begin() + e.position;
                if (std::any_of(first, first + e.pages, [](int i) { return i != empty; })) continue;
                e.goal = e.position;
            } else {
                if (requests == maxRequests || (requests && bytes + e.source.bytes > batchBytes)) continue;
                e.goal = placement(e.pages);
                if (e.goal == empty) continue;
                ++requests;
                bytes += e.source.bytes;
            }
            std::fill_n(planned.begin() + e.goal, e.pages, int(id));
            remaining -= e.pages;
        }
        if (!requests) {
            // The same priority order gives the same page plan until a
            // transfer starts. A stationary view need not scan the pool.
            settled = visible;
            return;
        }

        // A displaced chain can still be sampled by the other frame.
        // Stop selecting it now, and free it only after both fences retire.
        for (unsigned i = 0; i < owner.size(); ++i) {
            if (planned[i] != empty && owner[i] != empty && planned[i] != owner[i])
                entries[owner[i]].retiring = true;
        }
        for (auto &e : entries) {
            if (e.retiring && !e.pins) {
                release(e);
                ++counters.evictions;
            }
        }
        auto &batch = reader->batch;
        batch.count = 0;
        for (const auto id : visible) {
            auto &e = entries[id];
            if (e.available || e.goal == empty) continue;
            const auto first = owner.begin() + e.goal;
            if (std::any_of(first, first + e.pages, [](int i) { return i != empty; })) continue;
            e.position = e.goal;
            std::fill_n(first, e.pages, int(id));
            e.detail = e.source;
            e.detail.offset = detailOffset + unsigned(e.position) * page;
            batch.jobs[batch.count++] = {id, e.source, pool + e.detail.offset};
        }
        if (batch.count) {
            std::sort(batch.jobs.begin(), batch.jobs.begin() + batch.count,
                      [](const Transfer &a, const Transfer &b) { return a.source.offset < b.source.offset; });
            counters.pending = batch.count;
            reader->start();
        }
    }
};

Cache::Cache(const Prepared &p, std::uint8_t *pool, std::uint32_t capacity)
    : impl(std::make_unique<Impl>(p, pool, capacity)) {}
Cache::~Cache() = default;

void Cache::begin(unsigned slot)
{
    if (slot >= 2) throw std::runtime_error("Invalid texture frame slot");
    auto &c = *impl;
    c.collect();
    c.slotBit = 1u << slot;
    ++c.frame;
    for (auto &entry : c.entries) {
        entry.pins &= ~c.slotBit;
        entry.priority = -1;
    }
    c.visible.clear();
}

void Cache::request(unsigned texture, float pixels, bool character)
{
    auto &c = *impl;
    if (texture >= c.entries.size()) throw std::runtime_error("Unknown texture request");
    auto &e = c.entries[texture];
    if (e.priority < 0) c.visible.push_back(texture);
    const float size = std::isfinite(pixels) ? std::clamp(pixels, 0.f, 4096.f) : 0;
    e.priority = std::max(e.priority, (1.f + size) * e.sizeScale + (character ? 8192.f : 0.f));
}

void Cache::submit()
{
    auto &c = *impl;
    c.schedule();
    c.counters.visible = unsigned(c.visible.size());
    c.counters.full = 0;
    for (const auto id : c.visible) {
        auto &e = c.entries[id];
        e.lastFrame = c.frame;
        if (e.available && !e.retiring) e.pins |= c.slotBit;
        if (binding(id).levels == e.originalLevels) ++c.counters.full;
    }
}

const Texture &Cache::binding(unsigned texture) const
{
    const auto &e = impl->entries.at(texture);
    return e.available && !e.retiring ? e.detail : e.tail;
}

Stats Cache::stats() const { return impl->counters; }

std::uint64_t Cache::metadataBytes() const
{
    const auto &c = *impl;
    return c.entries.capacity()*sizeof(Entry) +
           (c.visible.capacity()+c.settled.capacity())*sizeof(unsigned) +
           (c.owner.capacity()+c.planned.capacity())*sizeof(int);
}
} // namespace dao::vita::texture_cache
