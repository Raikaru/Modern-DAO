#if defined(_WIN32) && !defined(DAO_STANDALONE_CORE)
#include "PCH/CorePCH.h"
#endif
#include "Multithreading/Event.h"
#include "Port/Sync.h"

// FUNCTION: 0x004E60D0
Multithreading::Event::Event(unsigned char initialState, unsigned char manualReset)
{
    // The first legacy argument is the initial state, the second selects manual reset.
    handle = ::dao::port::sync::create(manualReset != 0, initialState != 0);
}

// FUNCTION: 0x004E6100
bool Multithreading::Event::Set()
{
    return ::dao::port::sync::signal(static_cast<::dao::port::sync::Event>(handle));
}

// FUNCTION: 0x004E6110
bool Multithreading::Event::Reset()
{
    return ::dao::port::sync::reset(static_cast<::dao::port::sync::Event>(handle));
}

// FUNCTION: 0x004E6120
bool Multithreading::Event::Wait(unsigned int timeoutMs)
{
    return ::dao::port::sync::wait(static_cast<::dao::port::sync::Event>(handle), timeoutMs);
}

// FUNCTION: 0x004E6140
Multithreading::Event::~Event()
{
    Set();
    ::dao::port::sync::close(static_cast<::dao::port::sync::Event>(handle));
}
