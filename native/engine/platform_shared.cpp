#include "PCH/AppPCH.h"
#include "Input/DeviceStates.h"
#include "CommitOptionsMessage.h"
#include "MessageRegistry.h"
#include "Gff4/FlatFile.h"
int Input::DeviceStates::s_nextDeviceIndex;
Messages::ClassInfo Messages::GameMessage::s_classInfo = {-1, 0};

Messages::ClassInfo CommitOptionsMessage::s_classInfo = {-1, 0};
// FUNCTION: 0x00413E50
Messages::ClassInfo *CommitOptionsMessage::GetType() const
{
    return StaticClassInfo();
}

// FUNCTION: 0x00413E90
void CommitOptionsMessage::InitType()
{
    if (StaticClassInfo()->id == -1)
    {
        Messages::GameMessage::StaticClassInfo();
    }
}
// FUNCTION: 0x004141E0
Messages::Message *CommitOptionsMessage::Clone()
{
    return new CommitOptionsMessage(*this);
}

// FUNCTION: 0x00414250
ECBase::ECString *CommitOptionsMessage::GetName()
{
    static ECBase::ECString s_name(L"CommitOptionsMessage");
    return &s_name;
}

// the exe folds this trivial body with Stub::NoOp_4 (0x00455850)
void CommitOptionsMessage::vf28(int)
{
}

// the exe folds this trivial body with Stub::NoOp_8 (0x00738C90)
void CommitOptionsMessage::vf1C(int, int)
{
}

// the exe folds this trivial body with Stub::NoOp_8 (0x00738C90)
void CommitOptionsMessage::vf24(int, int)
{
}

// the exe folds this trivial body with bytes c21000cccccc (0x0041D430)
void CommitOptionsMessage::vf20(int, int, int, int)
{
}
// FUNCTION: 0x00414600
bool ECBase::ECString::operator<(const ECString &other)
{
    unsigned n = other.size();
    const wchar_t *s = other.c_str();
    return compare(0, size(), s, n) < 0;
}
