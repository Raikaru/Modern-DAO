#pragma once
#include "Port/Vegetation.h"
#include "CSpeedTreeRT.h"
#ifdef DAO_SPEEDTREE_BATCH
#include "SpeedTreeBatch.h"
#endif

namespace dao { namespace port { namespace vegetation {
// These are borrowed references. The bridge sends only its own numeric tree ID.
inline TreeRef borrow(CSpeedTreeRT *tree) { return reinterpret_cast<TreeRef>(tree); }
inline CSpeedTreeRT *native(TreeRef tree) { return reinterpret_cast<CSpeedTreeRT *>(tree); }

inline Detail detail(const CSpeedTreeRT::SLodValues &v)
{
    return {v.branchLod, v.branchAlpha, v.frondLod, v.frondAlpha, v.leafLod0, v.leafLod1,
            v.leafAlpha0, v.leafAlpha1, v.billboardFade};
}

inline Detail evaluate(CSpeedTreeRT &tree, float level)
{
    CSpeedTreeRT::SLodValues values;
    tree.GetLodValues(values, level);
    return detail(values);
}

#ifdef DAO_SPEEDTREE_BATCH
inline void evaluate(dao_tree::LodQuery *queries, std::size_t count)
{
    dao_tree::EvaluateLods(queries, count);
}
#endif
}}} // namespace dao::port::vegetation
