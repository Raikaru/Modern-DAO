#pragma once
#include "Port/MatrixProduct.h"

namespace dao::port
{
// A mesh consumes only the first three rows of the skinning transform.
// Update and draw preparation are serialized on the scene thread. Store
// one dirty bit in the space that used to hold the unused fourth row.
// Never expose this cache to the render worker, which consumes a copy.
class alignas(16) SkinRows
{
    PoseRow rows[3]{};
    bool pending = false;

  public:
    void invalidate() { pending = true; }
    bool dirty() const { return pending; }

    const PoseRow *resolve(const PoseRow *model, const PoseRow *inverseBind)
    {
        if (pending)
        {
            PoseRow product[4];
            multiplyRows(product, model, inverseBind);
            std::memcpy(rows, product, sizeof(rows));
            pending = false;
        }
        return rows;
    }
};
static_assert(sizeof(SkinRows) == 4 * sizeof(PoseRow));
} // namespace dao::port
