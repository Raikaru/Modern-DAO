#pragma once
#include "Port/Visibility.h"

namespace Renderer
{
struct UmbraBinding
{
    UmbraBinding() = default;
    ~UmbraBinding();
    UmbraBinding(const UmbraBinding &) = delete;
    UmbraBinding &operator=(const UmbraBinding &) = delete;

    ::dao::port::visibility::Proxy object = nullptr;
    ::dao::port::visibility::Proxy shadowObject = nullptr;
    ::dao::port::visibility::Model model = nullptr;
    bool enabled = false;
};
} // namespace Renderer
