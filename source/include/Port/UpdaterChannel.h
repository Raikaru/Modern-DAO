#pragma once
#include <memory>

namespace dao { namespace port { namespace updater {
// Optional local companion service. A clone of OnlineFeatures shares the
// connection and does not close the original's sockets when it is destroyed.
enum class Receive { Data, Pending, Closed, Failed };
struct Read
{
    Receive result;
    unsigned count;
};
class Channel
{
  public:
    virtual ~Channel() = default;
    virtual bool connectControl(unsigned port) = 0;
    virtual bool openHeartbeat(unsigned port) = 0;
    virtual void closeControl() = 0;
    virtual void closeHeartbeat() = 0;
    virtual bool sendCommand(const char *bytes, unsigned count) = 0;
    virtual Read readControl(char *bytes, unsigned capacity) = 0;
    virtual Read readHeartbeat(char *bytes, unsigned capacity) = 0;
};
using Connection = std::shared_ptr<Channel>;

// No endpoint is opened on an installation without the local updater.
// Querying service status takes less privilege than starting a service.
template<class Host>
Connection openChannel(Host &host, unsigned &error)
{
    if (!host.installed())
    {
        error = host.error();
        return {};
    }
    return host.createChannel(error);
}
}}} // namespace dao::port::updater
