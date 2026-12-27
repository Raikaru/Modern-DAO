#pragma once
#include "Umbra/ReferenceCount.h"

namespace Umbra
{
class Model;
class Cell;
class Matrix4x4;
class Object : public ReferenceCount
{
  public:
    static Object *create(Model *model); // 0x00A1C756
    void setCell(Cell *cell);            // 0x00A1C750
    // Names inferred from SyncUmbraProperties (0x0053AD40), UpdateEmitters (0x00467380)
    // and AddNode (0x004678F0).
    enum Property
    {
        Enabled = 0,   // follows the renderable's visibility
        Unbounded = 7, // set until the proxy receives bounds
        Occluder = 8   // disabled for translucent meshes and secondary proxies
    };
    bool test(Property) const;                     // imported (UMBRA.DLL)
    void set(Property, bool);                      // imported
    void setObjectToCellMatrix(const Matrix4x4 &); // imported
};
} // namespace Umbra
