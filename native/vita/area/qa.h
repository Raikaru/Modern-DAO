#pragma once
#include "renderer.h"
#include <string>

namespace dao::vita {
// Execute at most one locally supplied request, then return. The renderer
// is created only after the request has been consumed and validated.
int qaMailbox(const std::string &packs, const std::string &mailbox,
              std::unique_ptr<Renderer> (*makeRenderer)(), bool (*stopRequested)(bool active));
} // namespace dao::vita
