#pragma once
#include "Port/MatrixProduct.h"

namespace dao::port
{
// A mesh consumes only the first three rows of the skinning transform.
// Update and draw preparation are serialized on the scene thread. Store
// one dirty bit in the space that used to hold the unused fourth row.
// Never expose this cache to the render worker, which consumes a copy.
class SkinRows
{
    __m128 rows[3]{};
    bool pending = false;

  public:
    void invalidate() { pending = true; }
    bool dirty() const { return pending; }

    const __m128 *resolve(const __m128 *model, const __m128 *inverseBind)
    {
        if (pending)
        {
            __m128 product[4];
            multiplyRows(product, model, inverseBind);
            std::memcpy(rows, product, sizeof(rows));
            pending = false;
        }
        return rows;
    }
};
static_assert(sizeof(SkinRows) == 4 * sizeof(__m128));
} // namespace dao::port
