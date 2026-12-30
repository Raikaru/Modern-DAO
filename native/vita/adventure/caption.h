#pragma once
#include <string>
#include <string_view>

namespace dao::vita::adventure {
// Convert the talk table's inline styles to a plain caption. Do this
// only for presentation. Scripts still read the original string.
std::string caption(std::string_view input);
} // namespace dao::vita::adventure
