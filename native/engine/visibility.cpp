// Single-cell CPU visibility. No occlusion queries are issued. A plane
// can reject a volume only if every point is outside that plane.
#include "visibility.hpp"
#include <glm/glm.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <chrono>
#include <mutex>
#include <memory>
#include <unordered_map>
#include <vector>

namespace Umbra
{
namespace
{
using glm::mat4;
using glm::vec3;
using glm::vec4;
static_assert(sizeof(mat4) == sizeof(Matrix4x4));
mat4 readMatrix(const Matrix4x4 &m)
{
    mat4 a;
    // The engine uses row vectors, so its rows become GLM columns.
    memcpy(&a, &m, sizeof(a));
    return a;
}
struct Entry
{
    std::shared_ptr<ReferenceCount> handle;
    std::shared_ptr<Entry> cell, model;
    void *user = nullptr;
    mat4 transform{1.f};
    Frustum lens;
    vec3 center{0}, extent{0};
    unsigned flags = 1, mask = ~0u;
};
struct Visibility
{
    std::recursive_mutex lock;
    std::unordered_map<const ReferenceCount *, std::shared_ptr<Entry>> handles;
    std::vector<Entry *> objects;
    template <class T> T *add()
    {
        auto e = std::make_shared<Entry>();
        auto h = std::make_shared<T>();
        e->handle = h;
        handles.emplace(h.get(), e);
        return h.get();
    }
    std::shared_ptr<Entry> get(const ReferenceCount *p)
    {
        return p ? handles.at(p) : nullptr;
    }
    Entry &at(const ReferenceCount *p)
    {
        return *handles.at(p);
    }
};
Visibility &registry()
{
    static Visibility r;
    return r;
}
struct Access : std::lock_guard<std::recursive_mutex>
{
    Access() : std::lock_guard<std::recursive_mutex>(registry().lock)
    {
    }
    Visibility *operator->()
    {
        return &registry();
    }
};
std::recursive_mutex serviceLock;
struct Event
{
    Commander::Viewer viewer;
    Commander::Instance instance;
    Matrix4x4 view{}, projection{};
    void *user = nullptr;
};
thread_local Event *current;
struct Scope
{
    Event *old = current;
    explicit Scope(Event *next)
    {
        current = next;
    }
    ~Scope()
    {
        current = old;
    }
};

bool intersects(const Entry &object, const mat4 &clip)
{
    if ((object.flags & (1u << Object::Unbounded)) || !object.model)
        return true;
    const auto &bounds = *object.model;
    const auto m = glm::transpose(clip * object.transform);
    const vec4 planes[] = {m[3] + m[0], m[3] - m[0], m[3] + m[1], m[3] - m[1], m[2], m[3] - m[2]};
    for (const auto &plane : planes)
    {
        vec3 normal(plane);
        const float dist = glm::dot(normal, bounds.center) + plane.w;
        // Match the original broad phase, which uses a box around each sphere.
        const float support = glm::dot(glm::abs(normal), bounds.extent);
        if (dist + support < -1.e-5f)
            return false;
    }
    return true;
}
} // namespace
void Library::init(LibraryDefs::MatrixFormat, LibraryDefs::Configuration, LibraryDefs::Services *)
{
    (void)registry();
}
void Library::exit()
{
    Access r;
    r->objects.clear();
    r->handles.clear();
}
LibraryDefs::Services::Services() = default;
LibraryDefs::Services::~Services() = default;
float LibraryDefs::Services::getTime()
{
    using Clock = std::chrono::steady_clock;
    static auto start = Clock::now();
    return std::chrono::duration<float>(Clock::now() - start).count();
}
void LibraryDefs::Services::enterMutex()
{
    serviceLock.lock();
}
void LibraryDefs::Services::leaveMutex()
{
    serviceLock.unlock();
}

Frustum::Frustum() : left(), right(), top(), bottom(), nearPlane(), farPlane(), ortho()
{
}
Commander::Commander() : unk4(0)
{
}
Commander::~Commander() = default;
void Commander::command(unsigned)
{
}
Commander::OcclusionQuery *Commander::getOcclusionQuery() const
{
    return nullptr;
}
const Commander::Viewer *Commander::getViewer() const
{
    return &current->viewer;
}
const Commander::Instance *Commander::getInstance() const
{
    return &current->instance;
}
const char *Commander::getTextMessage() const
{
    return "";
}
LibraryDefs::LineType Commander::getLine3D(Vector3 &, Vector3 &, Vector4 &) const
{
    return {};
}
void *Commander::Instance::getUserPointer() const
{
    return current->user;
}
void Commander::Viewer::getProjectionMatrix(Matrix4x4 &m, Handedness) const
{
    m = current->projection;
}
void Commander::Viewer::getCellToCameraMatrix(Matrix4x4 &m) const
{
    m = current->view;
}
int Commander::OcclusionQuery::getIndex() const
{
    return -1;
}
bool Commander::OcclusionQuery::getWaitForResult() const
{
    return false;
}
void Commander::OcclusionQuery::setResult(bool, int)
{
}
int Commander::OcclusionQuery::getVertexCount() const
{
    return 0;
}
int Commander::OcclusionQuery::getTriangleCount() const
{
    return 0;
}
const Vector3i *Commander::OcclusionQuery::getTriangles() const
{
    return nullptr;
}
const Vector3 *Commander::OcclusionQuery::getVertices() const
{
    return nullptr;
}

bool ReferenceCount::release() const
{
    Access r;
    auto it = r->handles.find(this);
    if (it == r->handles.end())
        return false;
    const bool last = it->second.use_count() == 1;
    if (it->second->model)
    {
        auto &v = r->objects;
        auto pos = std::find(v.begin(), v.end(), it->second.get());
        if (pos != v.end())
        {
            *pos = v.back();
            v.pop_back();
        }
    }
    r->handles.erase(it);
    return last;
}
void *ReferenceCount::getUserPointer() const
{
    return Access()->at(this).user;
}
void ReferenceCount::setUserPointer(void *user)
{
    Access()->at(this).user = user;
}
Camera *Camera::create()
{
    return Access()->add<Camera>();
}
Cell *Cell::create()
{
    return Access()->add<Cell>();
}
OBBModel *OBBModel::create(const Vector3 &a, const Vector3 &b)
{
    Access r;
    auto *p = r->add<OBBModel>();
    auto &e = r->at(p);
    vec3 lo{a.x, a.y, a.z}, hi{b.x, b.y, b.z};
    e.center = (lo + hi) * 0.5f;
    e.extent = glm::abs(hi - lo) * 0.5f;
    return p;
}
SphereModel *SphereModel::create(const Vector3 &c, float radius)
{
    Access r;
    auto *p = r->add<SphereModel>();
    auto &e = r->at(p);
    e.center = {c.x, c.y, c.z};
    e.extent = vec3(std::abs(radius));
    return p;
}
Object *Object::create(Model *model)
{
    if (!model)
        return nullptr;
    Access r;
    auto *p = r->add<Object>();
    auto &e = r->at(p);
    e.model = r->get(model);
    r->objects.push_back(&e);
    return p;
}
void Cell::setCellToWorldMatrix(const Matrix4x4 &m)
{
    Access()->at(this).transform = readMatrix(m);
}
void Object::setObjectToCellMatrix(const Matrix4x4 &m)
{
    Access()->at(this).transform = readMatrix(m);
}
void Object::setCell(Cell *c)
{
    Access r;
    r->at(this).cell = r->get(c);
}
void Object::set(Property prop, bool value)
{
    Access r;
    if (unsigned(prop) >= 32)
        return;
    auto &flags = r->at(this).flags;
    if (value)
        flags |= 1u << prop;
    else
        flags &= ~(1u << prop);
}
bool Object::test(Property prop) const
{
    return unsigned(prop) < 32 && (Access()->at(this).flags & (1u << prop));
}
void Camera::setCell(Cell *cell)
{
    Access r;
    r->at(this).cell = r->get(cell);
}
void Camera::setBitMask(unsigned mask)
{
    Access()->at(this).mask = mask;
}
void Camera::setFrustum(const Frustum &f)
{
    Access()->at(this).lens = f;
}
void Camera::setCameraToCellMatrix(const Matrix4x4 &m)
{
    Access()->at(this).transform = readMatrix(m);
}
void Camera::setParameters(int, int, unsigned flags, float, float)
{
    Access()->at(this).flags = flags;
}
void Camera::resolveVisibility(Commander *sink, int, float) const
{
    if (!sink)
        return;
    Access r;
    auto &camera = r->at(this);
    auto &f = camera.lens;
    const bool valid =
        f.left != f.right && f.top != f.bottom && f.nearPlane != f.farPlane && (f.ortho || f.nearPlane > 0.f);
    mat4 projection(1.f);
    if (valid)
    {
        if (f.ortho)
            projection = glm::orthoLH_ZO(f.left, f.right, f.bottom, f.top, f.nearPlane, f.farPlane);
        else
            projection = glm::frustumLH_ZO(f.left, f.right, f.bottom, f.top, f.nearPlane, f.farPlane);
    }
    auto view = glm::inverse(camera.transform);
    const auto clip = projection * view;
    Event e;
    Scope scope(&e);
    memcpy(&e.view, &view, sizeof(view));
    memcpy(&e.projection, &projection, sizeof(projection));
    sink->command(0);
    if (!camera.cell || !camera.mask)
        return;
    std::vector<Entry *> visible;
    for (auto *obj : r->objects)
    {
        if (!obj->user || obj->cell != camera.cell || !(obj->flags & 1))
            continue;
        if (valid && (camera.flags & 1) && !intersects(*obj, clip))
            continue;
        visible.push_back(obj);
    }
    // The main camera needs a depth prepass even without hardware
    // occlusion queries. Its end callback copies depth and clears targets.
    if (camera.flags & 2)
    {
        sink->command(0xa0);
        sink->command(0x20);
        for (const auto *obj : visible)
            if (obj->flags & (1u << Object::Occluder))
            {
                e.user = obj->user;
                sink->command(0x90);
            }
        sink->command(0x91);
        sink->command(0xa1);
    }
    sink->command(0x20);
    for (const auto *obj : visible)
    {
        e.user = obj->user;
        sink->command(0x30);
    }
}
} // namespace Umbra
