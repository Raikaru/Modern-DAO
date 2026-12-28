// libstdc++ can emit the sized forms for vector storage and virtual
// destructors. Route them through the same allocator used by operator new.
#include <new>
void operator delete(void *p, std::size_t) noexcept
{
    ::operator delete(p);
}
void operator delete[](void *p, std::size_t) noexcept
{
    ::operator delete[](p);
}
