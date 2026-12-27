#pragma once
#include "Port/Signal.h"

namespace dao { namespace port { namespace sync {
using Section = std::recursive_mutex;
inline void initialize(Section &) {}
inline void destroy(Section &) {}
inline bool enter(Section &guard, bool wait)
{
    if (!wait)
        return guard.try_lock();
    guard.lock();
    return true;
}
inline void leave(Section &guard) { guard.unlock(); }

using Event = Signal *;
inline Event create(bool manual, bool initial) { return new Signal(manual, initial); }
inline bool signal(Event e) { return e && e->set(); }
inline bool reset(Event e) { return e && e->reset(); }
inline bool wait(Event e, unsigned ms) { return e && e->wait(ms); }
inline void close(Event e) { delete e; }
}}} // namespace dao::port::sync
