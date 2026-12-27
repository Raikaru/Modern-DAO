#pragma once

namespace Graphics
{
class IRenderableNode;
class IBaseObject;
}

// Scene metadata is owned by the binding. A query only borrows this pair.
struct UserPointer
{
    Graphics::IRenderableNode *node;
    Graphics::IBaseObject *object;
};
