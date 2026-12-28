#pragma once
// Physics::PhysicsAllocator, the engine's NxUserAllocator (malloc/mallocDEBUG
// 0x008192B0/realloc 0x008192C0/free). Get() is inline: the scene constructor
// 0x0082DA80 expands it (the static's guard, its construction, atexit for its
// destructor) override; 0x008192E0 is its out-of-line copy.
#if defined(_WIN32) && !defined(WIN32)
#define WIN32
#endif
#include <NxUserAllocator.h>
namespace Physics
{
class PhysicsAllocator : public NxUserAllocator
{
  public:
    static PhysicsAllocator *Get()
    {
        static PhysicsAllocator s_instance;
        return &s_instance;
    }
    virtual ~PhysicsAllocator()
    {
    }
    virtual void *malloc(size_t size) override;
    virtual void *malloc(size_t size, NxMemoryType type) override;
    virtual void *mallocDEBUG(size_t size, const char *fileName, int line) override;
    virtual void *mallocDEBUG(size_t size, const char *fileName, int line, const char *className, NxMemoryType type) override;
    virtual void *realloc(void *memory, size_t size) override;
    virtual void free(void *memory) override;
};
} // namespace Physics
