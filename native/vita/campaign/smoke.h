#pragma once

namespace dao::vita::campaign {
// Runs the shared campaign VM with an original, self-contained test rule.
// Does not open an installation, game scripts, saves or a network connection.
bool smokeTest() noexcept;
} // namespace dao::vita::campaign
