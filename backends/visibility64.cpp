// The game owns the renderer and all user pointers. Dispatch callbacks on the
// thread calling resolveVisibility so its D3D9 device and state remain current.
#include "visibility.h"
#include <chrono>

using namespace visibility;
namespace
{
struct Event
{
    Commander::Viewer viewer;
    Commander::Instance instance;
    Commander::OcclusionQuery query;
    Matrix4x4 projection{}, view{};
    Vector3 from{}, to{};
    Vector4 color{0,0,0,0};
    LibraryDefs::LineType line{};
    void *user = nullptr;
    int index = 0, pixels = 0;
    bool wait = false, answered = false, ready = false;
    std::string text;
    std::vector<Vector3> vertices;
    std::vector<unsigned> indices;
};
thread_local Event *current = nullptr;

struct Current
{
    Event *previous = current;
    explicit Current(Event *p) { current = p; }
    ~Current() { current = previous; }
};

struct State
{
    struct Entry { std::shared_ptr<ReferenceCount> ref; void *user; };
    std::map<Word, Entry> entries;
    std::map<const ReferenceCount *, Word> ids;
    Child child{L"dao-visibility-x86.exe"};
    Packet pending{Commands};
    LibraryDefs::Services *services = nullptr;
    Word next = 1;

    Word Key(const ReferenceCount *ref) const { return ref ? ids.at(ref) : 0; }
    void *UserData(Word id) { return id ? entries.at(id).user : nullptr; }

    void Replay(Commander *sink, Packet &in, Packet &out)
    {
        Check(sink != nullptr, "Missing render callback");
        Event e;
        Current scope(&e);
        while (in.Left()) {
            Word code = in.U();
            switch (code) {
            case 0x20:
                e.projection = in.Get<Matrix4x4>();
                e.view = in.Get<Matrix4x4>();
                break;
            case 0x30: case 0x90: e.user = UserData(in.U()); break;
            case 0x60: e.text = in.Text(); break;
            case 0x62:
                e.line = LibraryDefs::LineType(in.U());
                e.from = in.Get<Vector3>();
                e.to = in.Get<Vector3>();
                in.Read(&e.color, sizeof(e.color));
                break;
            case 0x80: case 0x81: e.index = in.I(); break;
            case 0x82:
                e.index = in.I();
                e.wait = in.Flag();
                e.answered = false;
                break;
            case 0x83:
                e.vertices.resize(in.Size(MaxTriangleCount));
                e.indices.resize(3 * in.Size(MaxTriangleCount));
                in.Read(e.vertices.data(), e.vertices.size() * sizeof(Vector3));
                in.Read(e.indices.data(), e.indices.size() * sizeof(unsigned));
                break;
            }
            sink->command(code);
            if (code == 0x82) {
                out.Flag(e.answered);
                if (e.answered) { out.Flag(e.ready); out.I(e.pixels); }
            }
        }
    }

    Packet Dispatch(const Packet &p, Commander *sink = nullptr)
    {
        Check(!current, "Recursive Umbra request during command dispatch");
        auto pipe = child.Pipe();
        pipe.Send(p);
        Packet in;
        while (pipe.Receive(in)) {
            if (in.op == Failure) throw std::runtime_error(in.Text());
            if (in.op == p.op && in.id == p.id) return in;
            Packet reply(in.op, in.id);
            switch (in.op) {
            case Emit: Replay(sink, in, reply); break;
            case CreateQuery: reply.Flag(services && services->vf10(in.id)); break;
            case DestroyQuery: if (services) services->vf14(in.id); break;
            case ServiceError: {
                std::string message = in.Text();
                if (services) services->error(message.data());
                break;
            }
            default: throw std::runtime_error("Unexpected visibility response");
            }
            in.End();
            pipe.Send(reply);
        }
        throw std::runtime_error("Visibility worker exited. Check umbra.dll and its x86 dependencies.");
    }

    void Flush()
    {
        if (!pending.bytes.empty()) {
            Packet batch(Commands);
            batch.bytes.swap(pending.bytes);
            Dispatch(batch).End();
        }
    }
    Data &Queue(Change cmd, const ReferenceCount *ref)
    {
        if (pending.bytes.size() > 1024 * 1024) Flush();
        pending.U(cmd);
        pending.U(Key(ref));
        return pending;
    }

    template<class T> T *Create(Packet &p)
    {
        Flush();
        p.id = next++;
        if (!Dispatch(p).Flag()) return nullptr;
        auto ptr = std::make_shared<T>();
        ids.emplace(ptr.get(), p.id);
        entries.emplace(p.id, Entry{ptr, nullptr});
        return ptr.get();
    }
};

std::recursive_mutex lock, serviceLock;
std::unique_ptr<State> state;
struct Access
{
    std::lock_guard<std::recursive_mutex> held{lock};
    State *operator->() const
    {
        Check(bool(state), "Umbra is not initialized");
        return state.get();
    }
};
} // namespace

namespace Umbra
{
void Library::init(LibraryDefs::MatrixFormat format, LibraryDefs::Configuration configuration,
                   LibraryDefs::Services *services)
{
    Access guard;
    Check(!state, "Umbra already initialized");
    auto newState = std::make_unique<State>();
    newState->services = services;
    Packet p(Init);
    p.U(format);
    p.U(configuration);
    newState->Dispatch(p).End();
    state = std::move(newState);
}
void Library::exit()
{
    Access s;
    if (!state) return;
    s->Flush();
    s->Dispatch(Packet(Shutdown)).End();
    s->child.Close();
    s->child.Wait(3000);
    state.reset();
}

LibraryDefs::Services::Services() = default;
LibraryDefs::Services::~Services() = default;
float LibraryDefs::Services::getTime()
{
    using Clock = std::chrono::steady_clock;
    static auto start = Clock::now();
    return std::chrono::duration<float>(Clock::now() - start).count();
}
void LibraryDefs::Services::enterMutex() { serviceLock.lock(); }
void LibraryDefs::Services::leaveMutex() { serviceLock.unlock(); }

Frustum::Frustum() : left(0), right(0), top(0), bottom(0), nearPlane(0), farPlane(0), ortho(0) {}
Commander::Commander() : unk4(0) {}
Commander::~Commander() = default;
void Commander::command(unsigned) {} // Base sink, overridden by the game's commanders.
Commander::OcclusionQuery *Commander::getOcclusionQuery() const { return &current->query; }
const Commander::Viewer *Commander::getViewer() const { return &current->viewer; }
const Commander::Instance *Commander::getInstance() const { return &current->instance; }
const char *Commander::getTextMessage() const { return current->text.c_str(); }
LibraryDefs::LineType Commander::getLine3D(Vector3 &a, Vector3 &b, Vector4 &color) const
{
    a = current->from; b = current->to; color = current->color;
    return current->line;
}
void *Commander::Instance::getUserPointer() const { return current->user; }
void Commander::Viewer::getProjectionMatrix(Matrix4x4 &m, Handedness type) const
{
    Check(int(type) == 2, "Only the game's D3D projection is supported");
    m = current->projection;
}
void Commander::Viewer::getCellToCameraMatrix(Matrix4x4 &m) const { m = current->view; }
int Commander::OcclusionQuery::getIndex() const { return current->index; }
bool Commander::OcclusionQuery::getWaitForResult() const { return current->wait; }
void Commander::OcclusionQuery::setResult(bool ready, int pixels)
{
    current->answered = true;
    current->ready = ready;
    current->pixels = pixels;
}
int Commander::OcclusionQuery::getVertexCount() const { return int(current->vertices.size()); }
int Commander::OcclusionQuery::getTriangleCount() const { return int(current->indices.size() / 3); }
const Vector3i *Commander::OcclusionQuery::getTriangles() const
{
    return reinterpret_cast<const Vector3i *>(current->indices.data());
}
const Vector3 *Commander::OcclusionQuery::getVertices() const { return current->vertices.data(); }

bool ReferenceCount::release() const
{
    Access s;
    Word id = s->Key(this);
    s->Flush();
    bool deleted = s->Dispatch(Packet(Release, id)).Flag();
    s->ids.erase(this);
    s->entries.erase(id);
    return deleted;
}
void *ReferenceCount::getUserPointer() const
{
    Access s;
    return s->UserData(s->Key(this));
}
void ReferenceCount::setUserPointer(void *user)
{
    Access s;
    s->entries.at(s->Key(this)).user = user;
    s->Queue(User, this).Flag(user != nullptr);
}

Camera *Camera::create() { Packet p(CreateCamera); return Access()->Create<Camera>(p); }
Cell *Cell::create() { Packet p(CreateCell); return Access()->Create<Cell>(p); }
OBBModel *OBBModel::create(const Vector3 &a, const Vector3 &b)
{
    Packet p(CreateBox);
    p.Store(a); p.Store(b);
    return Access()->Create<OBBModel>(p);
}
SphereModel *SphereModel::create(const Vector3 &center, float radius)
{
    Packet p(CreateSphere);
    p.Store(center); p.F(radius);
    return Access()->Create<SphereModel>(p);
}
Object *Object::create(Model *model)
{
    Access s;
    Packet p(CreateObject);
    p.U(s->Key(model));
    return s->Create<Object>(p);
}
void Cell::setCellToWorldMatrix(const Matrix4x4 &m) { Access()->Queue(CellMatrix, this).Store(m); }
void Object::setObjectToCellMatrix(const Matrix4x4 &m) { Access()->Queue(ObjectMatrix, this).Store(m); }
void Object::setCell(Cell *cell)
{
    Access s;
    s->Queue(ObjectCell, this).U(s->Key(cell));
}
void Object::set(Property prop, bool value)
{
    Access s;
    auto &p = s->Queue(visibility::Property, this);
    p.U(prop); p.Flag(value);
}
bool Object::test(Property prop) const
{
    Access s;
    s->Flush();
    Packet p(TestProperty, s->Key(this));
    p.U(prop);
    return s->Dispatch(p).Flag();
}

void Camera::setCell(Cell *cell)
{
    Access s;
    s->Queue(CameraCell, this).U(s->Key(cell));
}
void Camera::setBitMask(unsigned mask) { Access()->Queue(Mask, this).U(mask); }
void Camera::setFrustum(const Frustum &f) { Access()->Queue(Lens, this).Store(f); }
void Camera::setCameraToCellMatrix(const Matrix4x4 &m) { Access()->Queue(CameraMatrix, this).Store(m); }
void Camera::setParameters(int w, int h, unsigned flags, float first, float last)
{
    Access s;
    auto &p = s->Queue(Parameters, this);
    p.I(w); p.I(h); p.U(flags); p.F(first); p.F(last);
}
void Camera::resolveVisibility(Commander *sink, int flags, float time) const
{
    Access s;
    s->Flush();
    Packet p(Resolve, s->Key(this));
    p.I(flags); p.F(time);
    s->Dispatch(p, sink).End();
}
} // namespace Umbra
