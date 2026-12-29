#pragma once
#include "area.h"

namespace dao::collision {
// Read geometry only. Acceleration structures are rebuilt for this platform.
// The caller supplies the shape kind from its enclosing PHY record.
Mesh decodeMesh(const void *data, size_t length, bool convex);

// Runtime-generated geometry (e.g. walkmesh builders) is never a vendor
// stream. Store a small, explicitly versioned record with no native pointers.
std::vector<unsigned char> packMesh(bool convex, const void *vertices, unsigned count, unsigned stride,
                                    const void *indices, unsigned triangles, unsigned indexWidth, bool flip);
} // namespace dao::collision
