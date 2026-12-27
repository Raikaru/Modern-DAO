#pragma once
#include "Port/Visibility.h"
#include "Renderer/VisibilityUser.h"
#include "Umbra/Commander.h"

namespace Renderer
{
class IPartitionUmbraCommander final : public Umbra::Commander
{
  public:
    IPartitionUmbraCommander() = default;
    ~IPartitionUmbraCommander() override = default;
    void command(unsigned int command) override; // 0x004552A0
    ::dao::port::visibility::ShadowSink *sink = nullptr;
};
} // namespace Renderer
