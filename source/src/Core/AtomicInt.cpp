#if defined(_WIN32) && !defined(DAO_STANDALONE_CORE)
#include "PCH/CorePCH.h"
#endif
#include "Multithreading/AtomicInt.h"

// FUNCTION: 0x004EBB40
void Multithreading::AtomicInt::Exchange(long v)
{
    value.exchange(static_cast<std::int32_t>(v));
}

// FUNCTION: 0x004EBB50
int Multithreading::AtomicInt::PostDecrement()
{
    return value.fetch_sub(1);
}

// folded in the exe with Stub::GetDword_0x0 (0x004621C0)
long Multithreading::AtomicInt::Get() const
{
    return value.load();
}
