#pragma once
#include "play.h"
#include "origin_recording.h"

namespace dao::vita::adventure::route {
// A staged test may resume only a previous prefix of these controls.
// Reject unrelated saves even if their generation or tick count matches.
// Attack events also record the selected target and success in the journal.
inline bool matchesPrefix(const checkpoint::Journal &journal)
{
    namespace cp=checkpoint;
    if (!priorSteps || journal.ticks()!=priorTicks || !journal.draft()) return false;
    cp::Cursor cursor(journal);
    cp::Event event;
    unsigned count=0;
    for (const auto &span : recording) {
        for (unsigned n=0;n<span.count && count<priorSteps;++n,++count) {
            do {
                if (!cursor.next(event)) return false;
                if (event.kind==cp::Kind::transition && !event.committed) return false;
            } while (event.kind==cp::Kind::transition);
            if (span.input<2) {
                const auto &v=event.controls;
                if (event.kind!=cp::Kind::tick || v.right!=span.right/1000.f ||
                    v.forward!=span.forward/1000.f || v.inspect!=(span.input==1) ||
                    v.reset || v.order || v.face || v.lookX || v.lookY || v.zoom) return false;
            } else if (span.input==9) {
                if (event.kind!=cp::Kind::attack || !event.accepted) return false;
            } else if (span.input==8) {
                if (event.kind!=cp::Kind::pause) return false;
            } else if (event.kind!=cp::Kind::key || event.key!=unsigned(span.input-2)) return false;
        }
        if (count==priorSteps) break;
    }
    while (cursor.next(event))
        if (event.kind!=cp::Kind::transition || !event.committed) return false;
    return count==priorSteps;
}
} // namespace dao::vita::adventure::route
