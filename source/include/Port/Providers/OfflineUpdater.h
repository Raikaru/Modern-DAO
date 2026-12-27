#pragma once
#include "Port/UpdateService.h"
#include "Port/UpdaterChannel.h"

namespace dao { namespace port { namespace updater {
// Hosts with no DAUpdaterSvc can still read installed content and use
// the local profile. There is no network or service-manager dependency.
class Backend final : public Service
{
  public:
    bool installed() const { return false; }
    Connection createChannel(unsigned &) { return {}; }
    bool manager() override { return false; }
    bool open() override { return false; }
    bool query(Status &) override { return false; }
    bool start() override { return false; }
    unsigned error() const override { return 0; }
};
}}} // namespace dao::port::updater
