#pragma once
#include <stdexcept>
#include <string>

namespace dao::vita::convert {
enum class HeadCover { none, open, full };

// CAppearance::HeadModels applies the equipped item's FullFace setting to
// the six compiled MORP slots. Slot 4 is the race-specific part.
inline std::string headPartModel(std::string model, unsigned slot, HeadCover cover)
{
    if (cover==HeadCover::none || slot==4) return model;
    if (cover==HeadCover::open) return slot==2 ? std::string{} : model;
    if (slot!=1) return {};
    // The eye model under a visor has a 2 immediately before the variation
    // letter. Preserve the exported model's detail suffix and extension.
    const auto lod = model.rfind('_');
    if (lod==std::string::npos || lod<2 || model.size()-lod!=6 ||
        model[lod+1]<'0' || model[lod+1]>'9' || model.compare(lod+2,4,".mmh")!=0)
        throw std::runtime_error("Invalid eye model for full-face helmet");
    model.insert(lod-1,1,'2');
    return model;
}
} // namespace dao::vita::convert
