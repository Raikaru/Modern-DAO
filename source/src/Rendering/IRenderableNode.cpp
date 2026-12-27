#include "PCH/GraphicsPCH.h"
#include "Graphics/IRenderableNode.h"
#include "GraphicsStructures/ObjectNode.h"
#include "Renderer/UmbraBinding.h"
#include "Port/Visibility.h"

namespace visibility = ::dao::port::visibility;

bool __cdecl MaskedFlagsDiffer(unsigned int mask, unsigned int a, unsigned int b);

// FUNCTION: 0x0053AD20
bool __cdecl MaskedFlagsDiffer(unsigned int mask, unsigned int a, unsigned int b)
{
    return (mask & a) != (mask & b);
}

namespace Graphics
{
// FUNCTION: 0x0053AD40
void IRenderableNode::SyncUmbraProperties(unsigned int oldFlags)
{
    Renderer::UmbraBinding *binding = umbraBlock;
    if (binding != 0)
    {
        visibility::Proxy object = binding->object;
        visibility::Proxy secondary = binding->shadowObject;
        unsigned int newFlags = flags;
        if (MaskedFlagsDiffer(0x400, oldFlags, newFlags) || MaskedFlagsDiffer(0x100, oldFlags, newFlags) ||
            MaskedFlagsDiffer(0x200, oldFlags, newFlags))
        {
            bool visible = true;
            if (newFlags & 0x700)
            {
                visible = false;
            }
            visibility::objects().enabled(object, visible);
            if (secondary != 0)
            {
                visibility::objects().enabled(secondary, visible);
            }
        }
        if (binding->enabled)
        {
            newFlags = flags;
            if (MaskedFlagsDiffer(0x10, oldFlags, newFlags))
            {
                visibility::objects().occluder(object, (newFlags & 0x10) == 0);
            }
        }
    }
    stamp = -1;
}
} // namespace Graphics

// FUNCTION: 0x0053AE30
Graphics::IRenderableNode::~IRenderableNode()
{
    delete umbraBlock;
    umbraBlock = 0;
}
