#pragma once
#include "physics/area.h"

namespace dao::vita {
// DCPK v1 stores the decoded static collision data. It preserves float bits,
// record order, shape filters and links, with no dependency on Box3D.
std::vector<std::uint8_t> packCollision(const collision::Area &area);

// Recognize the signature even if the version is unsupported. Only the
// unpacker accepts a specific version and validates the complete payload.
bool isPackedCollision(const void *data, std::size_t bytes);
collision::Area unpackCollision(const void *data, std::size_t bytes);
} // namespace dao::vita
