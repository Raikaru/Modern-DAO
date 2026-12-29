// Compare the original and x64 command streams on a deterministic moving scene.
// The query sink supplies measured test values without a Direct3D device.
#if defined(DAO_LINUX_ENGINE)
#include "visibility.hpp"
#include <stdexcept>
#include <vector>
namespace visibility {
using namespace Umbra;
using Byte = unsigned char;
void Check(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
}
#else
#include "visibility.h"
#endif
#include <array>
#include <set>
#include <cmath>

using namespace visibility;
namespace
{
struct Services final : LibraryDefs::Services
{
    std::set<unsigned> queries;
    unsigned creates = 0, destroys = 0, errors = 0;
    void error(char *s) override { ++errors; fprintf(stderr,"Umbra error %s\n",s ? s : ""); }
#if defined(DAO_LINUX_ENGINE)
    void *allocateMemory(unsigned n) override { return std::malloc(n); }
    void deallocateMemory(void *p) override { std::free(p); }
#else
    void *allocateMemory(unsigned n) override { return _aligned_malloc(n, 16); }
    void deallocateMemory(void *p) override { _aligned_free(p); }
#endif
    bool vf10(unsigned n) override { ++creates; return queries.insert(n).second; }
    void vf14(unsigned n) override { ++destroys; queries.erase(n); }
};

struct Observer final : Commander
{
    unsigned calls[256]{};
    unsigned frame = 0, vertices = 0, triangles = 0;
    unsigned long long visible = 0;
    unsigned long long view = 14695981039346656037ull;
    void command(unsigned id) override
    {
        if (id < std::size(calls)) ++calls[id];
        switch (id) {
        case 0x20: {
            Matrix4x4 p{}, v{};
            getViewer()->getProjectionMatrix(p, Viewer::Handedness(2));
            getViewer()->getCellToCameraMatrix(v);
            for (auto *m : {&p, &v}) {
                auto *b = reinterpret_cast<Byte *>(m);
                for (unsigned i = 0; i < sizeof(*m); ++i)
                    view = (view ^ b[i]) * 1099511628211ull;
            }
            break;
        }
        case 0x30:
        case 0x90: {
            auto *which = static_cast<unsigned *>(getInstance()->getUserPointer());
            Check(which && *which < 64, "Wrong visible object identity");
            if (id == 0x30) visible |= 1ull << *which;
            break;
        }
        case 0x80: case 0x81:
            Check(getOcclusionQuery()->getIndex() >= 0, "Query index");
            break;
        case 0x82: {
            auto *q = getOcclusionQuery();
            Check(q->getIndex() >= 0, "Query result index");
            (void)q->getWaitForResult();
            q->setResult(true, frame == 7 ? 0 : 1000);
            break;
        }
        case 0x83: {
            auto *q = getOcclusionQuery();
            auto *points = q->getVertices();
            auto *indices = reinterpret_cast<const unsigned *>(q->getTriangles());
            int nv = q->getVertexCount(), nt = q->getTriangleCount();
            Check(nv > 0 && nt > 0 && points && indices, "Missing occlusion mesh");
            for (int i = 0; i < nv; ++i)
                Check(std::isfinite(points[i].x) && std::isfinite(points[i].y) && std::isfinite(points[i].z),
                      "Non-finite occlusion geometry");
            for (int i = 0; i < nt * 3; ++i)
                Check(indices[i] < unsigned(nv), "Occlusion triangle index");
            vertices += nv;
            triangles += nt;
            break;
        }
        case 0x60: (void)getTextMessage(); break;
        case 0x62: {
            Vector3 a{}, b{};
            Vector4 color(0,0,0,0);
            (void)getLine3D(a,b,color);
            break;
        }
        }
    }
};

Matrix4x4 Translate(float x, float y, float z)
{
    Matrix4x4 m{};
    m.d3d._11 = m.d3d._22 = m.d3d._33 = m.d3d._44 = 1;
    m.d3d._41 = x; m.d3d._42 = y; m.d3d._43 = z;
    return m;
}

#if defined(DAO_LINUX_ENGINE)
// Exercise cell changes, disabled objects, payload changes and swap-removal
// across several membership words. The reference walks every live object in
// slot order. Use simple boxes fully inside or outside an orthographic view.
void CheckMembership()
{
    struct Recorder final : Commander {
        std::vector<void *> depth, color;
        void command(unsigned id) override
        {
            if (id == 0x90) depth.push_back(getInstance()->getUserPointer());
            if (id == 0x30) color.push_back(getInstance()->getUserPointer());
        }
    };
    struct Slot {
        Object *object;
        unsigned *payload;
        Cell *cell;
        bool enabled, outside, unbounded, occluder;
    };
    Frustum f;
    f.left = f.bottom = -5;
    f.right = f.top = 5;
    f.nearPlane = 1;
    f.farPlane = 10;
    f.ortho = 1;
    auto *camera = Camera::create();
    camera->setCameraToCellMatrix(Translate(0, 0, 0));
    camera->setFrustum(f);
    Cell *cells[] = {Cell::create(), Cell::create(), Cell::create()};
    auto *model = OBBModel::create({-1, -1, -1}, {1, 1, 1});
    std::array<unsigned, 321> ids{};
    std::vector<Slot> slots;
    auto apply = [](const Slot &s) {
        s.object->setUserPointer(s.payload);
        s.object->setCell(s.cell);
        s.object->set(Object::Enabled, s.enabled);
        s.object->set(Object::Unbounded, s.unbounded);
        s.object->set(Object::Occluder, s.occluder);
        s.object->setObjectToCellMatrix(Translate(s.outside ? 20.f : 0.f, 0, 4));
    };
    auto check = [&](Cell *cell, unsigned flags, unsigned mask) {
        Recorder expected, actual;
        camera->setCell(cell);
        camera->setBitMask(mask);
        camera->setParameters(1280, 720, flags, 1.f, 1.f);
        camera->resolveVisibility(&actual, 1, 0);
        for (const auto &s : slots) {
            if (!cell || !mask || s.cell != cell || !s.enabled || !s.payload) continue;
            if ((flags & 1) && s.outside && !s.unbounded) continue;
            expected.color.push_back(s.payload);
            if ((flags & 2) && s.occluder) expected.depth.push_back(s.payload);
        }
        Check(expected.color == actual.color && expected.depth == actual.depth,
              "Cell membership, culling or draw order changed");
    };
    for (unsigned i = 0; i < ids.size(); ++i) {
        ids[i] = i;
        slots.push_back({Object::create(model), &ids[i], cells[i % 3], i % 5 != 0,
                         i % 4 == 0, i % 6 == 0, i % 7 == 0});
        apply(slots.back());
    }
    Check(!model->release(), "Object lost shared model");
    check(nullptr, 3, 1);
    check(cells[1], 3, 0);
    for (unsigned n = 0; !slots.empty(); ++n) {
        const auto index = (n * 67 + 63) % slots.size();
        auto &slot = slots[index];
        slot.cell = n % 7 ? cells[(n + 1) % 3] : nullptr;
        slot.enabled = !slot.enabled;
        slot.outside = !slot.outside;
        slot.unbounded = !slot.unbounded;
        slot.occluder = !slot.occluder;
        if (n % 4 == 0) slot.payload = nullptr;
        apply(slot);
        for (auto *cell : cells) check(cell, 3, 1);
        const auto hole = (n * 13 + 64) % slots.size();
        Check(slots[hole].object->release(), "Object retained after removal");
        slots[hole] = slots.back();
        slots.pop_back();
        for (auto *cell : cells) check(cell, n % 4, 1);
    }
    camera->release();
    for (auto *cell : cells) Check(cell->release(), "Cell retained after removal");
}
#endif

void Test(FILE *f)
{
    Services services;
    Library::init(LibraryDefs::MatrixFormat(0), LibraryDefs::Configuration(1), &services);
    {
        Observer observer;
        auto *cell = Cell::create();
        auto *other = Cell::create();
        auto *cam = Camera::create();
        auto *box = OBBModel::create({-1,-1,-1},{1,1,1});
        auto *sphere = SphereModel::create({0,0,0}, 0.8f);
        Check(cell && other && cam && box && sphere, "Umbra factories");
        cell->setCellToWorldMatrix(Translate(0,0,0));
        other->setCellToWorldMatrix(Translate(0,0,0));
        cam->setCell(cell);
        cam->setBitMask(1);
        Frustum fr;
        fprintf(stderr, "defaults %.3f %.3f %.3f %.3f %.3f %.3f %d\n",
                fr.left,fr.right,fr.top,fr.bottom,fr.nearPlane,fr.farPlane,fr.ortho);
        fr.left = fr.bottom = -0.1f;
        fr.right = fr.top = fr.nearPlane = 0.1f;
        fr.farPlane = 100.f;
        fr.ortho = 0;
        cam->setFrustum(fr);
        std::array<Object *, 52> objects{};
        unsigned ids[52]{};
        for (unsigned i = 0; i < objects.size(); ++i) {
            auto *model = i % 2 ? static_cast<Model *>(box) : static_cast<Model *>(sphere);
            Object *obj = objects[i] = Object::create(model);
            Check(obj, "Object factory");
            ids[i] = i;
            obj->setUserPointer(&ids[i]);
            obj->setCell(cell);
            obj->set(Object::Occluder, i % 3 == 1);
            float sign = i % 4 < 2 ? 1.f : -1.f;
            float x = (int(i % 13) - 6) * 2.5f;
            obj->setObjectToCellMatrix(Translate(x, 0.f, sign * (4.f + i * 0.31f)));
            Check(obj->getUserPointer() == &ids[i], "Lost object payload");
        }
        objects[50]->setCell(other);
        objects[51]->set(Object::Unbounded, true);
        Check(objects[51]->test(Object::Unbounded), "Property round trip");
        bool deleted = box->release();
        sphere->release();
        fprintf(stderr,"Early release result %d\n",int(deleted));
        fputs("frame,visible_mask,instances,views,queries,results,draws,vertices,triangles,view_hash\n",f);
        for (unsigned frame = 0; frame < 12; ++frame) {
            if (frame == 1) objects[51]->set(Object::Enabled, false);
            if (frame == 2) {
                objects[51]->set(Object::Enabled, true);
                objects[50]->setCell(cell);
                objects[50]->set(Object::Unbounded, true);
            }
            if (frame == 3) {
                objects[51]->set(Object::Unbounded, false);
                objects[51]->setObjectToCellMatrix(Translate(500, 0, 5));
            }
            if (frame == 10) {
                fr.ortho = 1;
                fr.left = fr.bottom = -6;
                fr.right = fr.top = 6;
                cam->setFrustum(fr);
            }
            cam->setParameters(1280, 720, frame < 4 || frame >= 10 ? 1 : 3, 1.f, 1.f);
            cam->setCameraToCellMatrix(Translate(frame == 1 ? 0.f : float(frame % 4) * 2, 0, 0));
            memset(observer.calls,0,sizeof(observer.calls));
            observer.visible = 0;
            observer.frame = frame;
            observer.vertices = observer.triangles = 0;
            cam->resolveVisibility(&observer, 1, 0);
            auto &n = observer.calls;
            fprintf(f,"%u,%016llx,%u,%u,%u,%u,%u,%u,%u,%016llx\n",
                    frame,observer.visible,n[0x30],n[0x20],n[0x80],n[0x82],n[0x83],
                    observer.vertices,observer.triangles,observer.view);
            fflush(f);
            Check(n[0] && n[0x30], "No reported visibility");
#if defined(DAO_LINUX_ENGINE)
            // The original renderer clears the depth target in this pass.
            const bool mainPass = frame >= 4 && frame < 10;
            Check(n[0xa0] == unsigned(mainPass) && n[0xa1] == unsigned(mainPass), "Depth pass boundaries");
            Check(n[0x91] == unsigned(mainPass) && n[0x20] == (mainPass ? 2u : 1u), "Missing view or depth flush");
            Check(!n[0x80] && !n[0x82] && !n[0x83], "Unexpected hardware query in CPU visibility");
#endif
            if (!frame) {
                Check(!(observer.visible & (1ull<<50)) && (observer.visible & (1ull<<51)),
                      "Cell or unbounded object");
            }
            if (frame == 1) Check(!(observer.visible & (1ull<<51)), "Disabled still visible");
            if (frame == 2) Check(observer.visible & (1ull<<50), "Cell change invisible");
        }
        for (auto *obj : objects) {
            obj->setUserPointer(nullptr);
            obj->release();
        }
        cam->release();
        cell->release();
        other->release();
    }
#if defined(DAO_LINUX_ENGINE)
    CheckMembership();
#endif
    Library::exit();
    fprintf(stderr, "Created %u destroyed %u live %zu errors %u\n",
            services.creates,services.destroys,services.queries.size(),services.errors);
    Check(services.queries.empty() && !services.errors, "Umbra service lifecycle");
}
} // namespace

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    try {
        std::unique_ptr<FILE, decltype(&fclose)> f(fopen(argv[1],"wb"),fclose);
        Check(bool(f), "Open visibility report");
        Test(f.get());
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Visibility test failed. %s\n", e.what());
        return 1;
    }
}
