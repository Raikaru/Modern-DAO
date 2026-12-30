#include "assets.h"
#include "light_streams.h"
#include "vertex_reuse.h"
#ifdef DAO_GXM_CULL_STATIC
#include "winding.h"
#endif
#ifdef DAO_GXM_STABLE_DEPTH
#include "depth_order.h"
#endif
#ifdef DAO_GXM_REORDER_OPAQUE
#include "index_order.h"
#endif

#include <algorithm>
#include <cstring>

namespace dao::vita::gxm {
namespace {
void requireSpan(unsigned start, unsigned count, unsigned total)
{
    if (start > total || count > total - start) throw std::runtime_error("Invalid area buffer range");
}

SceGxmTextureFormat gpuFormat(unsigned format)
{
    if (format == bc1) return SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR;
    if (format == bc3) return SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR;
    return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
}

void describe(SceGxmTexture *tex, const Texture &t, const std::uint8_t *address)
{
    check(sceGxmTextureInitSwizzled(tex, address, gpuFormat(t.format), t.width, t.height, t.levels),
          "GXM texture");
    check(sceGxmTextureSetMinFilter(tex, SCE_GXM_TEXTURE_FILTER_LINEAR), "GXM min filter");
    check(sceGxmTextureSetMagFilter(tex, SCE_GXM_TEXTURE_FILTER_LINEAR), "GXM mag filter");
    check(sceGxmTextureSetMipFilter(tex, t.levels > 1 ? SCE_GXM_TEXTURE_MIP_FILTER_ENABLED :
                                                        SCE_GXM_TEXTURE_MIP_FILTER_DISABLED), "GXM mip filter");
    check(sceGxmTextureSetUAddrMode(tex, SCE_GXM_TEXTURE_ADDR_REPEAT), "GXM repeat U");
    check(sceGxmTextureSetVAddrMode(tex, SCE_GXM_TEXTURE_ADDR_REPEAT), "GXM repeat V");
}
} // namespace

Assets::Assets(const Upload &data) : header(data.header)
{
    if ((header.meshes && !data.meshes) || (header.instances && !data.instances) ||
        (header.vertices && !data.vertices) || (header.indices && !data.indices) ||
        (header.textures && (!data.textures || (!data.texels && !data.streamed))))
        throw std::runtime_error("Incomplete area upload");
    loadTextures(data);
    VertexReuse layout(data);
    loadGeometry(data,layout);
    loadLighting(data,layout);
    destinations.resize(actors.size());
#ifdef DAO_GXM_PARALLEL_ACTORS
    if (!actors.empty()) {
        auto worker = std::make_unique<AreaWorker>();
        if (worker->launch("DAO pose upload",this,[](void *owner) {
                static_cast<Assets *>(owner)->stageActors();
            })) {
            actorWorker = std::move(worker);
        }
    }
#endif
}

void Assets::loadTextures(const Upload &data)
{
    std::uint64_t total = 0;
    for (unsigned i = 0; i < header.textures; ++i) {
        const Texture &t = data.textures[i];
        requireSpan(t.offset, t.bytes, header.textureBytes);
        total += rounded(textureBytes(t), SCE_GXM_TEXTURE_ALIGNMENT);
        mipLevels += t.levels;
        compressed += t.format != rgba8;
    }
    textures[0].resize(header.textures);
    if (data.streamed) {
        const auto &p = *data.streamed;
        if (p.textureBytes != header.textureBytes || p.originals.size() != header.textures ||
            std::memcmp(p.originals.data(), data.textures, header.textures * sizeof(Texture)))
            throw std::runtime_error("Texture archive does not match geometry");
        textures[1].resize(header.textures);
        for (auto &table : offsets) table.assign(header.textures, ~0u);
        texels.allocate("DAO texture pool", p.poolBytes, Block::Kind::asset);
        cache = std::make_unique<texture_cache::Cache>(p, texels.data(), texels.size());
        return;
    }

    texels.allocate("DAO textures", total, Block::Kind::asset);
    std::uint8_t *dst = texels.data();
    for (unsigned i = 0; i < header.textures; ++i) {
        const Texture &t = data.textures[i];
        swizzle(t, data.texels + t.offset, dst);
        describe(&textures[0][i], t, dst);
        dst += rounded(t.bytes, SCE_GXM_TEXTURE_ALIGNMENT);
    }
}

void Assets::loadGeometry(const Upload &data, VertexReuse &layout)
{
    std::uint64_t indexBytes = 0, animatedCount = 0;
#ifdef DAO_GXM_STABLE_DEPTH
    // Static batches arrive sorted by material. A mesh beyond the last
    // cutout never needs a reversed copy. A missing copy just limits
    // how much of the draw list can move behind solid geometry.
    unsigned endTexture = 0, reverseBudget = 2u << 20;
    for (unsigned i = 0; i < header.meshes; ++i) {
        const auto &m = data.meshes[i];
        if ((m.flags & (player | cutout)) == cutout)
            endTexture = std::max(endTexture, unsigned(m.texture)+1);
    }
#endif
#ifdef DAO_GXM_REORDER_OPAQUE
    IndexOrder order;
    std::vector<std::uint16_t> opaque;
    opaque.reserve(std::min<unsigned>(header.indices, IndexOrder::capacity));
#endif
    geometry.reserve(header.meshes);
    for (unsigned i = 0; i < header.meshes; ++i) {
        const Mesh &m = data.meshes[i];
        requireSpan(m.firstVertex, m.vertexCount, header.vertices);
        requireSpan(m.firstIndex, m.indexCount, header.indices);
        if (m.texture >= header.textures || !m.vertexCount || m.vertexCount > 65536 ||
            !m.indexCount || m.indexCount % 3)
            throw std::runtime_error("Invalid GXM mesh");
        const auto *src = data.indices + m.firstIndex;
        const auto largest = *std::max_element(src, src + m.indexCount);
        if (largest >= m.vertexCount) throw std::runtime_error("Invalid mesh-local index");

        // Use the narrow stream whenever possible. SceGxm reserves the
        // highest 16-bit values even though the DAV file format allows them.
        const bool wide = largest >= indexLimit;
        geometry.push_back({m, checkedSize(indexBytes), wide});
        indexBytes += rounded(std::uint64_t(m.indexCount) * (wide ? 4 : 2), 4);
        if (m.flags & player) {
            geometry.back().actor = unsigned(actors.size());
            actors.push_back({checkedSize(animatedCount)});
            animatedCount += m.vertexCount;
        } else if (useBounds(m)) {
#ifdef DAO_GXM_REORDER_OPAQUE
            const auto first = opaque.size();
            if (order.append(m, src, opaque)) {
                geometry.back().opaqueOffset = unsigned(first * sizeof(std::uint16_t));
                src = opaque.data() + first;
            }
#endif
            geometry.back().firstBounds = unsigned(bounds.size());
            appendBounds(bounds, data.vertices + m.firstVertex, src, m.indexCount);
        }
#ifdef DAO_GXM_STABLE_DEPTH
        if (!wide && !(m.flags & player) && m.texture < endTexture && m.indexCount <= reverseBudget/2) {
            auto &g = geometry.back();
            g.box = rangeBounds(data.vertices + m.firstVertex, src, m.indexCount);
            g.reverseOffset = checkedSize(indexBytes);
            const auto bytes = rounded(std::uint64_t(m.indexCount)*sizeof(std::uint16_t), 4);
            indexBytes += bytes;
            reverseBudget -= unsigned(bytes);
        }
#endif
    }
#ifdef DAO_GXM_MERGE_STATIC
    // Visibility and optional triangle reordering above always see the
    // authored input, so neither changes when stream packing is enabled.
#ifdef DAO_GXM_VERTEX_FETCH
    header.vertices = layout.build([&](unsigned i) -> const std::uint16_t * {
        const auto &g = geometry[i];
#ifdef DAO_GXM_REORDER_OPAQUE
        if (g.opaqueOffset != none)
            return opaque.data() + g.opaqueOffset / sizeof(std::uint16_t);
#endif
        return data.indices + g.mesh.firstIndex;
    });
#else
    header.vertices = layout.build();
#endif
#endif
    const auto bytes = checkedSize(std::uint64_t(header.vertices) * sizeof(TexturedVertex));
    vertices.allocate("DAO vertices", bytes, Block::Kind::asset);
    // Recoloring, billboards and unanimated actors can need the original
    // material after upload. Keep this CPU-only copy in cached main RAM
    // instead of reading vertex data back from uncached GPU memory.
    material.resize(header.vertices);
    auto pack = [&](unsigned offset, const Vertex *src, unsigned count) {
        packVertices(vertices.data<TexturedVertex>() + offset, src, count);
        for (unsigned i = 0; i < count; ++i) {
            const auto &v = src[i];
            material[offset+i] = {v.rgba, v.nx, v.ny, v.nz, v.nw};
        }
    };
    if (layout.active()) {
        for (unsigned i = 0; i < geometry.size(); ++i) {
            auto &m = geometry[i].mesh;
            m = layout.meshes()[i];
            pack(m.firstVertex,layout.vertices(i),m.vertexCount);
        }
    } else {
        pack(0,data.vertices,header.vertices);
    }
#ifdef DAO_GXM_REORDER_OPAQUE
    const auto tail = checkedSize(indexBytes);
    indexBytes += opaque.size() * sizeof(std::uint16_t);
    if (!opaque.empty()) {
        for (unsigned i = 0; i < geometry.size(); ++i) {
            auto &g = geometry[i];
            if (g.opaqueOffset == none) continue;
            if (const auto *local = layout.map(i)) {
                auto *dst = opaque.data() + g.opaqueOffset / sizeof(std::uint16_t);
                for (unsigned k = 0; k < g.mesh.indexCount; ++k) dst[k] = local[dst[k]];
            }
            g.opaqueOffset += tail;
        }
    }
#endif
    indices.allocate("DAO indices", indexBytes, Block::Kind::asset);
#ifdef DAO_GXM_REORDER_OPAQUE
    if (!opaque.empty())
        std::memcpy(indices.data() + tail, opaque.data(), opaque.size() * sizeof(std::uint16_t));
#endif
    for (unsigned i = 0; i < geometry.size(); ++i) {
        const auto &g = geometry[i];
        const auto *local = layout.map(i);
        const auto *src = data.indices + g.mesh.firstIndex;
        auto *dst = indices.data() + g.indexOffset;
        auto copy = [&](auto *out) {
            if (local) {
                for (unsigned k = 0; k < g.mesh.indexCount; ++k) out[k] = local[src[k]];
            } else {
                std::copy_n(src,g.mesh.indexCount,out);
            }
        };
        if (g.wide) copy(reinterpret_cast<std::uint32_t *>(dst));
        else copy(reinterpret_cast<std::uint16_t *>(dst));
#ifdef DAO_GXM_STABLE_DEPTH
        if (g.reverseOffset != none) {
#ifdef DAO_GXM_REORDER_OPAQUE
            if (g.opaqueOffset != none) {
                src = opaque.data() + (g.opaqueOffset-tail)/sizeof(*src);
                local = nullptr; // already remapped above
            }
#endif
            auto *reverse = reinterpret_cast<std::uint16_t *>(indices.data() + g.reverseOffset);
            reverseTriangles(reverse, src, g.mesh.indexCount, local);
        }
#endif
    }
    animatedCapacity = checkedSize(animatedCount);
    // Stable ranges for both copies. Growing a billboard stream must
    // never relocate a pose that the GPU can still read from another slot.
    for (auto &block : poses)
        block.allocate("DAO poses", animatedCount * (sizeof(TexturedVertex) + sizeof(std::uint32_t)));
}

void Assets::loadLighting(const Upload &data, VertexReuse &layout)
{
    Upload packed = data;
    packed.meshes = layout.meshes();
    const LightStreams streams(packed);
    for (unsigned slot = 0; slot < 2; ++slot) reserveFrame(slot, 0, streams.moving);
    colors.allocate("DAO baked colors", streams.baked * sizeof(std::uint32_t), Block::Kind::asset);
    auto *dst = colors.data<std::uint32_t>();
#ifdef DAO_GXM_CULL_STATIC
    std::vector<gfx::Cull> fronts(header.meshes);
    for (unsigned i = 0; i < header.meshes; ++i) {
        const auto &m = data.meshes[i];
        fronts[i] = staticWinding(m,data.vertices+m.firstVertex,data.indices+m.firstIndex);
    }
#endif
    lighting.reserve(header.instances);
    for (unsigned i = 0; i < header.instances; ++i) {
        const auto &instance = data.instances[i];
        const auto &m = geometry[instance.mesh].mesh;
        Light light{instance.mesh, instance.tint};
#ifdef DAO_GXM_CULL_STATIC
        light.front = instanceWinding(fronts[instance.mesh],instance);
#endif
        if (streams.source[i] != i) {
            light.stream = lighting[streams.source[i]].stream;
        } else if (!(m.flags & (player | billboard))) {
            illuminate(header, instance.model, layout.vertices(instance.mesh), m, instance.tint, dst);
            light.stream = dst;
            dst += m.vertexCount;
        }
        lighting.push_back(light);
    }
}

void Assets::stageActor(Actor &actor, const Batch &batch, const Mesh &mesh, unsigned slot, Draw &draw)
{
    // Directional lighting ignores translation. Camera matrices and actor
    // movement still update draw.clip on every frame.
    const auto &m = batch.model;
    const std::array<float,9> basis{m[0],m[1],m[2], m[4],m[5],m[6], m[8],m[9],m[10]};
    const bool animated = batch.animated != nullptr;
    const bool reuse = batch.poseRevision && actor.revision == batch.poseRevision &&
                       actor.animated == animated && actor.tint == batch.tint && actor.basis == basis;
    unsigned copy = actor.latest;
    if (!reuse) {
        copy ^= 1;
        // A failed prepare can retry the same frame slot without retiring
        // its neighbor. In that case the last write may still be unused
        // while the older copy remains pinned by that neighboring frame.
        if (actor.colorCopy[slot ^ 1] == copy) copy ^= 1;
    }
    auto *base = poses[copy].data<TexturedVertex>();
    auto *lit = reinterpret_cast<std::uint32_t *>(base + animatedCapacity) + actor.first;
    if (!reuse) {
        actor.revision = 0;
        if (animated) {
            illuminate(header, m.data(), batch.animated, mesh, batch.tint, lit);
        } else {
            relight(header, m.data(), material.data() + mesh.firstVertex, mesh, batch.tint, lit);
        }
        actor.latest = copy;
        actor.animated = animated;
        actor.tint = batch.tint;
        actor.basis = basis;
        actor.revision = batch.poseRevision;
    }
    actor.colorCopy[slot] = copy;
    if (animated) {
        const auto position = actor.positions.bind(slot,copy,batch.poseRevision,[&](unsigned index) {
            packVertices(poses[index].data<TexturedVertex>() + actor.first, batch.animated, mesh.vertexCount);
        });
        draw.vertices = poses[position].data<TexturedVertex>() + actor.first;
    }
    draw.colors = lit;
}

#ifdef DAO_GXM_PARALLEL_ACTORS
void Assets::stageActors()
{
    // Read immutable frame data only. Draw descriptors, textures and
    // GXM API calls all stay on the render thread. Invalid mesh indices
    // are rejected there. Unwinding waits for the worker to finish.
    for (const auto &batch : actorFrame->batches) {
        if (batch.mesh >= geometry.size()) continue;
        const auto &g = geometry[batch.mesh];
        if (g.actor == none) continue;
        auto &actor = actors[g.actor];
        if (actor.colorCopy[actorSlot] != none) continue;
        Draw prepared{};
        prepared.vertices = vertices.data<TexturedVertex>() + g.mesh.firstVertex;
        stageActor(actor,batch,g.mesh,actorSlot,prepared);
        actor.vertices = prepared.vertices;
        actor.colors = prepared.colors;
    }
}
#endif

void Assets::reserveFrame(unsigned slot, std::uint64_t vertexCount, std::uint64_t colorCount)
{
    const auto bytes = vertexCount * sizeof(TexturedVertex) + colorCount * sizeof(std::uint32_t);
    if (!bytes) return;
    auto &block = fallback[slot];
    if (block && bytes <= block->size()) return;
    auto fresh = std::make_unique<Block>();
    fresh->allocate("DAO dynamic", bytes);
    block.swap(fresh);
#ifdef DAO_GXM_REUSE_LIGHTS
    lights[slot].invalidate();
#endif
}

void Assets::prepare(const Frame &frame, unsigned slot, std::vector<Draw> &out)
{
    if (slot >= 2) throw std::runtime_error("Invalid GXM frame slot");
    for (auto &actor : actors) {
        actor.colorCopy[slot] = none;
        actor.positions.retire(slot);
    }
    std::fill(destinations.begin(),destinations.end(),nullptr);
#ifdef DAO_GXM_PARALLEL_ACTORS
    actorFrame = &frame;
    actorSlot = slot;
    const bool parallel = actorWorker && !frame.batches.empty();
    AreaWorker::Run upload(parallel ? actorWorker.get() : nullptr);
#endif
    if (cache) {
        // The renderer waited for this slot before calling prepare. The
        // other slot's descriptors and pinned pages cannot be modified.
        cache->begin(slot);
        for (const auto &batch : frame.batches) {
            if (batch.mesh >= geometry.size()) throw std::runtime_error("Invalid draw mesh");
            const auto &m = geometry[batch.mesh].mesh;
            cache->request(m.texture, batch.projectedPixels, (m.flags & player) != 0);
        }
        cache->submit();
    }
    auto &table = textures[cache ? slot : 0];
    // Multiple placements with the same model-space pose can consume
    // one skinned vertex stream. Each yaw still needs its own lighting.
    // Count scratch allocations before resolving any of their pointers.
    std::uint64_t dynamicVertices = 0, dynamicColors = 0;
    out.resize(frame.batches.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto &batch = frame.batches[i];
        if (batch.mesh >= geometry.size()) throw std::runtime_error("Invalid draw mesh");
        const auto &g = geometry[batch.mesh];
        const auto &m = g.mesh;
        if (batch.animated && !(m.flags & player))
            throw std::runtime_error("Unexpected animation on a static mesh");
        Draw &draw = out[i];
        draw.colors = nullptr;
#ifdef DAO_GXM_CULL_STATIC
        draw.front = gfx::Cull::none;
#endif
        if (batch.instance != 0xffffffffu) {
            if (batch.instance >= lighting.size() || lighting[batch.instance].mesh != batch.mesh)
                throw std::runtime_error("Invalid cached lighting reference");
            const auto &light = lighting[batch.instance];
            if (light.tint == batch.tint) {
                draw.colors = light.stream;
#ifdef DAO_GXM_CULL_STATIC
                draw.front = light.front;
#endif
            }
        }
        draw.vertices = vertices.data<TexturedVertex>() + m.firstVertex;
        bool pending = false;
        if (g.actor != none) {
            auto &first = destinations[g.actor];
            if (!first) {
                first = &draw;
#ifdef DAO_GXM_PARALLEL_ACTORS
                if (parallel) pending = true;
                else
#endif
                    stageActor(actors[g.actor], batch, m, slot, draw);
            } else if (batch.animated && batch.animated==frame.batches[first-out.data()].animated) {
                // The worker may still be publishing the first draw.
                // Resolve this reference after its completion below.
                draw.vertices = nullptr;
            }
        }
        if (!pending && !draw.colors) {
            dynamicColors += m.vertexCount;
            if (batch.animated && draw.vertices) dynamicVertices += m.vertexCount;
        }
        draw.indices = indices.data() + g.indexOffset;
        if (cache) {
            const auto &t = cache->binding(m.texture);
            auto &old = offsets[slot][m.texture];
            if (old != t.offset) {
                describe(&table[m.texture], t, texels.data() + t.offset);
                old = t.offset;
            }
        }
        draw.texture = &table[m.texture];
        draw.count = m.indexCount;
        draw.wide = g.wide;
        draw.cut = m.flags & cutout;
        draw.blend = !draw.cut && ((m.flags & billboard) || (batch.tint >> 24) != 255);
        draw.clip = projection(batch.clip);
#ifdef DAO_GXM_STABLE_DEPTH
        draw.atClear = false;
        draw.reverse = nullptr;
        draw.reverseCount = 0;
#endif
#ifdef DAO_GXM_REORDER_OPAQUE
        if (g.opaqueOffset != none) {
            // Bounds describe the reordered list. A fading instance must
            // draw its complete authored sequence for correct blending.
            if (draw.blend) continue;
            draw.indices = indices.data() + g.opaqueOffset;
        }
#endif
        const auto *boxes = g.firstBounds == none ? nullptr : bounds.data() + g.firstBounds;
        const auto span = visibleSpan(boxes, draw.count, draw.clip);
        draw.indices += span.first * (draw.wide ? 4 : 2);
        draw.count = span.count;
#ifdef DAO_GXM_STABLE_DEPTH
        if (draw.count && g.reverseOffset != none) {
            draw.atClear = !beforeFarPlane(g.box, draw.clip);
            const auto reverse = reverseSpan(span, m.indexCount);
            draw.reverse = indices.data() + g.reverseOffset + reverse.first*sizeof(std::uint16_t);
            draw.reverseCount = reverse.count;
        }
#endif
    }
#ifdef DAO_GXM_PARALLEL_ACTORS
    if (parallel) {
        upload.wait();
        for (unsigned i = 0; i < destinations.size(); ++i) {
            if (auto *draw = destinations[i]) {
                draw->vertices = actors[i].vertices;
                draw->colors = actors[i].colors;
            }
        }
    }
#endif
    if (!dynamicColors) return;

    reserveFrame(slot, dynamicVertices, dynamicColors);
#ifdef DAO_GXM_REUSE_LIGHTS
    lights[slot].begin();
#endif
    auto *skinned = fallback[slot]->data<TexturedVertex>();
    auto *dst = reinterpret_cast<std::uint32_t *>(skinned + dynamicVertices);
    unsigned cursor = 0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        auto &draw = out[i];
        if (draw.colors) continue;
        const auto &batch = frame.batches[i];
        const auto &m = geometry[batch.mesh].mesh;
#ifdef DAO_GXM_REUSE_LIGHTS
        if (!draw.vertices) {
            const auto source = DynamicLights::source(frame.batches,i);
            if (source != i) {
                draw.vertices = out[source].vertices;
                draw.colors = out[source].colors;
                continue;
            }
        }
        const bool reuse = lights[slot].reuse(batch,dst);
#else
        constexpr bool reuse = false;
#endif
        if (!reuse) {
            if (batch.animated)
                illuminate(header, batch.model.data(), batch.animated, m, batch.tint, dst);
            else
                relight(header, batch.model.data(), material.data() + m.firstVertex, m, batch.tint, dst);
        }
        draw.colors = dst;
        dst += m.vertexCount;
        if (!draw.vertices) {
            draw.vertices = destinations[geometry[batch.mesh].actor]->vertices;
        } else if (batch.animated) {
            requireSpan(cursor, m.vertexCount, unsigned(dynamicVertices));
            draw.vertices = skinned + cursor;
            packVertices(skinned + cursor, batch.animated, m.vertexCount);
            cursor += m.vertexCount;
        }
    }
#ifdef DAO_GXM_REUSE_LIGHTS
    lights[slot].finish();
#endif
}

void Assets::measure(gfx::Usage &out) const
{
    out.geometryBytes = vertices.size() + indices.size();
    out.textureBytes = texels.size();
    out.instanceBytes = colors.size();
    out.stagingBytes += material.capacity() * sizeof(LightInput);
    for (unsigned slot = 0; slot < 2; ++slot) {
        out.stagingBytes += poses[slot].size();
        if (fallback[slot]) out.stagingBytes += fallback[slot]->size();
    }
    out.stagingBytes += textureStats().stagingBytes;
    out.compressedTextures = compressed;
    out.mipLevels = mipLevels;
}

RendererMetadata Assets::metadata() const
{
    RendererMetadata result;
    result.geometry = geometry.capacity()*sizeof(Geometry) + bounds.capacity()*sizeof(Bounds);
    result.lighting = lighting.capacity()*sizeof(Light);
    result.actors = actors.capacity()*sizeof(Actor);
    result.actors += destinations.capacity()*sizeof(Draw *);
#ifdef DAO_GXM_PARALLEL_ACTORS
#ifdef DAO_VITA
    if (actorWorker) result.workerStack = AreaWorker::stackBytes;
#endif
#endif
    for (unsigned slot = 0; slot < 2; ++slot) {
#ifdef DAO_GXM_REUSE_LIGHTS
        result.lighting += lights[slot].bytes();
#endif
        result.textures += textures[slot].capacity()*sizeof(SceGxmTexture) +
                           offsets[slot].capacity()*sizeof(unsigned);
    }
    if (cache) result.textures += cache->metadataBytes();
    return result;
}

texture_cache::Stats Assets::textureStats() const
{
    return cache ? cache->stats() : texture_cache::Stats{};
}
} // namespace dao::vita::gxm
