// Umbra runs in this Win32 worker. Renderer objects, GPU queries and all game
// pointers stay in the caller. Batch commands up to a decision or service call.
#include "visibility.h"

using namespace visibility;
namespace
{
const auto Game = Stream::Standard();

class Sender final : public Commander
{
    Packet events{Emit};
public:
    void Flush(OcclusionQuery *question = nullptr)
    {
        if (events.bytes.empty()) return;
        auto response = Game.Call(events);
        events.bytes.clear();
        if (question && response.Flag()) {
            bool ready = response.Flag();
            int pixels = response.I();
            question->setResult(ready, pixels);
        }
        response.End();
    }

    void command(unsigned code) override
    {
        events.U(code);
        switch (code) {
        case 0x20: {
            Matrix4x4 projection{}, world{};
            getViewer()->getProjectionMatrix(projection, Viewer::Handedness(2));
            getViewer()->getCellToCameraMatrix(world);
            events.Store(projection);
            events.Store(world);
            break;
        }
        case 0x30: case 0x90: {
            auto *id = static_cast<const Word *>(getInstance()->getUserPointer());
            events.U(id ? *id : 0);
            break;
        }
        case 0x60: events.Text(getTextMessage()); break;
        case 0x62: {
            Vector3 start{}, stop{};
            Vector4 color(0,0,0,0);
            auto type = getLine3D(start, stop, color);
            events.U(type);
            events.Store(start);
            events.Store(stop);
            events.Store(color);
            break;
        }
        case 0x80: case 0x81:
            events.I(getOcclusionQuery()->getIndex());
            break;
        case 0x82: {
            auto *q = getOcclusionQuery();
            events.I(q->getIndex());
            events.Flag(q->getWaitForResult());
            Flush(q);
            return;
        }
        case 0x83: {
            auto *q = getOcclusionQuery();
            Word points = Count(q->getVertexCount(), MaxTriangleCount);
            Word faces = Count(q->getTriangleCount(), MaxTriangleCount);
            events.U(points);
            events.U(faces);
            events.Put(q->getVertices(), points * sizeof(Vector3));
            events.Put(q->getTriangles(), faces * 3 * sizeof(int));
            break;
        }
        }
        if (events.bytes.size() >= 1024 * 1024) Flush();
    }
};

class Services final : public LibraryDefs::Services
{
public:
    Sender *active = nullptr;
    Packet Notify(const Packet &p)
    {
        if (active) active->Flush();
        return Game.Call(p);
    }
    void error(char *message) override
    {
        Packet p(ServiceError);
        p.Text(message);
        Notify(p);
    }
    void *allocateMemory(unsigned bytes) override { return _aligned_malloc(bytes, 16); }
    void deallocateMemory(void *address) override { _aligned_free(address); }
    bool vf10(unsigned key) override { return Notify(Packet(CreateQuery, key)).Flag(); }
    void vf14(unsigned key) override { Notify(Packet(DestroyQuery, key)); }
};

struct Scene
{
    struct Item { Word key, kind; ReferenceCount *ref; };
    std::map<Word, Item> items;
    std::unique_ptr<Services> services;

    template<class T> T *As(Word key, Action kind)
    {
        if (!key) return nullptr;
        auto &item = items.at(key);
        Check(item.kind == kind || (kind == CreateBox && item.kind == CreateSphere),
              "Unexpected kind of Umbra object");
        return static_cast<T *>(item.ref);
    }

    void Apply(Data &in)
    {
        while (in.Left()) {
            auto cmd = in.U();
            auto id = in.U();
            auto &item = items.at(id);
            switch (cmd) {
            case User: item.ref->setUserPointer(in.Flag() ? &item.key : nullptr); break;
            case CellMatrix: As<Cell>(id, CreateCell)->setCellToWorldMatrix(in.Get<Matrix4x4>()); break;
            case CameraMatrix: As<Camera>(id, CreateCamera)->setCameraToCellMatrix(in.Get<Matrix4x4>()); break;
            case ObjectMatrix: As<Object>(id, CreateObject)->setObjectToCellMatrix(in.Get<Matrix4x4>()); break;
            case ObjectCell: As<Object>(id, CreateObject)->setCell(As<Cell>(in.U(), CreateCell)); break;
            case CameraCell: As<Camera>(id, CreateCamera)->setCell(As<Cell>(in.U(), CreateCell)); break;
            case Property: {
                auto prop = Object::Property(in.U());
                As<Object>(id, CreateObject)->set(prop, in.Flag());
                break;
            }
            case Parameters: {
                int width = in.I(), height = in.I();
                auto flags = in.U();
                float first = in.F(), last = in.F();
                As<Camera>(id, CreateCamera)->setParameters(width, height, flags, first, last);
                break;
            }
            case Mask: As<Camera>(id, CreateCamera)->setBitMask(in.U()); break;
            case Lens: As<Camera>(id, CreateCamera)->setFrustum(in.Get<Frustum>()); break;
            default: throw std::runtime_error("Unknown Umbra state change");
            }
        }
    }

    void Dispatch(Packet &in, Packet &out)
    {
        auto id = in.id;
        ReferenceCount *object = nullptr;
        switch (in.op) {
        case Init: {
            Check(!services, "Duplicate Umbra initialization");
            services = std::make_unique<Services>();
            auto format = LibraryDefs::MatrixFormat(in.U());
            auto config = LibraryDefs::Configuration(in.U());
            Library::init(format, config, services.get());
            return;
        }
        case Shutdown:
            Library::exit();
            services.reset();
            items.clear();
            return;
        case Defaults: out.Store(Frustum()); return;
        case CreateCamera: object = Camera::create(); break;
        case CreateCell: object = Cell::create(); break;
        case CreateBox: {
            auto lo = in.Get<Vector3>();
            object = OBBModel::create(lo, in.Get<Vector3>());
            break;
        }
        case CreateSphere: {
            auto center = in.Get<Vector3>();
            object = SphereModel::create(center, in.F());
            break;
        }
        case CreateObject: object = Object::create(As<Model>(in.U(), CreateBox)); break;
        case Release: {
            auto *ref = items.at(id).ref;
            // An object may still be held internally, e.g. by a model user.
            ref->setUserPointer(nullptr);
            out.Flag(ref->release());
            items.erase(id);
            return;
        }
        case TestProperty:
            out.Flag(As<Object>(id, CreateObject)->test(Object::Property(in.U())));
            return;
        case Commands: Apply(in); return;
        case Resolve: {
            auto *camera = As<Camera>(id, CreateCamera);
            int flags = in.I();
            float seconds = in.F();
            Sender renderer;
            services->active = &renderer;
            try {
                camera->resolveVisibility(&renderer, flags, seconds);
                renderer.Flush();
            } catch (...) {
                services->active = nullptr;
                throw;
            }
            services->active = nullptr;
            return;
        }
        default: throw std::runtime_error("Unknown Umbra request");
        }
        if (object)
            Check(id && items.emplace(id, Item{id, in.op, object}).second, "Duplicate Umbra id");
        out.Flag(object != nullptr);
    }
};
} // namespace

int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "--stdio")) return 2;
    try {
        Scene scene;
        Game.Serve([&](Packet &in, Packet &out) { scene.Dispatch(in, out); });
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Visibility worker ended. %s\n", e.what());
        return 1;
    }
}
