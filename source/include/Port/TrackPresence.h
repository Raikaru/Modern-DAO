#pragma once
#include <cstddef>

namespace dao::port
{
// A clip rebind replaces a complete row. Presence means any row still
// stores a key for that export, including a released row awaiting reuse.
// The playhead's key index can change independently on every sample.
template <class Cursor> void refreshTrackPresence(Cursor *tracks, unsigned rows, unsigned columns)
{
    if (!rows)
        return;
    for (unsigned column = 0; column < columns; ++column)
    {
        bool found = false;
        for (unsigned row = 0; row < rows; ++row)
        {
            if (tracks[std::size_t(row) * columns + column].keys)
            {
                found = true;
                break;
            }
        }
        tracks[column].hasBoundKey = found;
    }
}
} // namespace dao::port
