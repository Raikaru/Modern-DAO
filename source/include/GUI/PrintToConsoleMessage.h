#pragma once
#include "GUI/GUIMessage.h"
#include "ECBase/ECString.h"
namespace Messages
{
struct ClassInfo;
}

namespace GUI
{
class PrintToConsoleMessage : public GUIMessage
{
  public:
    PrintToConsoleMessage(const ECBase::ECString &text, int kind, float seconds);
    virtual Messages::ClassInfo *GetType() const;
    virtual Messages::Message *Clone();
    virtual void InitType();
    virtual void Read(Messages::DataStream *ar);
    static Messages::Message *Create();
    DAO_DECLARE_CLASS_INFO_FORCED(GUI::GUIMessage::StaticClassInfo())
    ECBase::ECString text;
    int kind;
    float seconds;
};
} // namespace GUI

// Free functions defined in PrintToConsoleMessage.cpp, declared here once for all users.
namespace GUI
{
void RegisterMessageFactories();
} // namespace GUI
