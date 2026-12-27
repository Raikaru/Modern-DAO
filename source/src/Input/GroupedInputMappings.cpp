// The original translation unit of the object 0x00892790..0x00895EB0 (tools/tu_map.py), functions in exe order
// (tools/tu_restore.py). InputBinding/Input (0x00891090..0x00892670) lives in src/Input/InputBinding.cpp.

#include "PCH/CorePCH.h"
#include "Input.h"
#include "Eclipse/GroupedInputMappings.h"
#include "InputWord.h"
#include "InputMapper.h"
#include "DisableKeyRemappingMessage.h"
#include "EclipseGame.h"
#include "EnableKeyRemappingMessage.h"
#include "IniFile.h"
#include "RawInputMessage.h"
#include "MessageRegistry.h"
#include "OnlineFeatures.h"
#include "SmartData/TokenManager.h"
#include "Messages/Private/MemberFunctionMessageHandler.h"
#include "KeyTexts.h"

// KeyTexts.h: this unit's copies of the four key text maps
// FUNCTION: 0x00AD4300 `dynamic initializer for 'g_keyboardKeyTexts''
// FUNCTION: 0x00AD4330 `dynamic initializer for 'g_mouseKeyTexts''
// FUNCTION: 0x00AD4360 `dynamic initializer for 'g_axisTexts''
// FUNCTION: 0x00AD4390 `dynamic initializer for 'g_triggerTexts''
// FUNCTION: 0x00AD8F20 `dynamic atexit destructor for 'g_keyboardKeyTexts''
// FUNCTION: 0x00AD8F30 `dynamic atexit destructor for 'g_mouseKeyTexts''
// FUNCTION: 0x00AD8F40 `dynamic atexit destructor for 'g_axisTexts''
// FUNCTION: 0x00AD8F50 `dynamic atexit destructor for 'g_triggerTexts''

extern Input *g_input;

Messages::ClassInfo Eclipse::GroupedInputMappings::s_classInfo = {-1, 0};

Eclipse::GroupedInputMappings *g_groupedInputMappings;

using namespace ECBase;

// FUNCTION: 0x00892790
// Inline linkage keeps VC8 from propagating the callee's register usage into
// RegisterClass 0x00895310.
inline Messages::ClassInfo *Eclipse::GroupedInputMappings::StaticClassInfo(){
    DAO_CLASS_INFO_BODY(SmartData::SmartObject::StaticClassInfo())}

// FUNCTION: 0x008927F0
ECBase::ECString Eclipse::GroupedInputMappings::GroupedInputs::GetName()
{
    return name;
}

// FUNCTION: 0x00892820
void Eclipse::GroupedInputMappings::AddMapperEntry(const InputWord &key, const InputWord &state,
                                                   const ECBase::ECString &text, const bool &flag)
{
    InputMapper::Get()->AddEntry(&key, &state, &text, &flag);
}

namespace
{
enum DeviceType
{
    KeyboardDevice = 0x10000000,
    MouseDevice = 0x20000000,
    AxisDevice = 0x30000000,
    GamepadDevice = 0x40000000
};
enum Modifier
{
    Shift = 0x100000,
    Control = 0x200000,
    Alt = 0x400000
};
} // namespace

// FUNCTION: 0x00892850
void Eclipse::GroupedInputMappings::BindWithModifierVariants(const InputWord &key, const int &input, bool withModifiers)
{
    if (withModifiers)
    {
        const int deviceBits = key.value & 0xf0000000;
        switch (deviceBits)
        {
        case KeyboardDevice:
        case MouseDevice: {
            // Each binding has its own address-taken code, mask and input words.
            unsigned int mouseBaseMask, mouseBaseCode;
            InputWord mouseBaseWord, mouseBaseBinding;
            unsigned int mouseShiftMask, mouseShiftCode;
            InputWord mouseShiftWord, mouseShiftBinding;
            unsigned int mouseAltMask, mouseAltCode;
            InputWord mouseAltWord, mouseAltBinding;
            unsigned int mouseControlMask, mouseControlCode;
            InputWord mouseControlWord, mouseControlBinding;
            unsigned int mouseShiftAltMask, mouseShiftAltCode;
            InputWord mouseShiftAltWord, mouseShiftAltBinding;
            unsigned int mouseControlAltMask, mouseControlAltCode;
            InputWord mouseControlAltWord, mouseControlAltBinding;
            unsigned int mouseShiftControlMask, mouseShiftControlCode;
            InputWord mouseShiftControlWord, mouseShiftControlBinding;
            unsigned int mouseShiftControlAltMask, mouseShiftControlAltCode;
            InputWord mouseShiftControlAltWord, mouseShiftControlAltBinding;
            if (deviceBits == MouseDevice)
            {
                mouseBaseMask = 0;
                mouseBaseCode = key.GetCode();
                mouseBaseBinding.CopyDword(mouseBaseWord.MakeMouse(mouseBaseCode, mouseBaseMask));
                Input::Get()->AppendBinding(&mouseBaseBinding, &input);

                mouseShiftMask = Shift;
                mouseShiftCode = key.GetCode();
                mouseShiftBinding.CopyDword(mouseShiftWord.MakeMouse(mouseShiftCode, mouseShiftMask));
                Input::Get()->AppendBinding(&mouseShiftBinding, &input);

                mouseAltMask = Alt;
                mouseAltCode = key.GetCode();
                mouseAltBinding.CopyDword(mouseAltWord.MakeMouse(mouseAltCode, mouseAltMask));
                Input::Get()->AppendBinding(&mouseAltBinding, &input);

                mouseControlMask = Control;
                mouseControlCode = key.GetCode();
                mouseControlBinding.CopyDword(mouseControlWord.MakeMouse(mouseControlCode, mouseControlMask));
                Input::Get()->AppendBinding(&mouseControlBinding, &input);

                mouseShiftAltMask = Shift | Alt;
                mouseShiftAltCode = key.GetCode();
                mouseShiftAltBinding.CopyDword(mouseShiftAltWord.MakeMouse(mouseShiftAltCode, mouseShiftAltMask));
                Input::Get()->AppendBinding(&mouseShiftAltBinding, &input);

                mouseControlAltMask = Control | Alt;
                mouseControlAltCode = key.GetCode();
                mouseControlAltBinding.CopyDword(
                    mouseControlAltWord.MakeMouse(mouseControlAltCode, mouseControlAltMask));
                Input::Get()->AppendBinding(&mouseControlAltBinding, &input);

                mouseShiftControlMask = Shift | Control;
                mouseShiftControlCode = key.GetCode();
                mouseShiftControlBinding.CopyDword(
                    mouseShiftControlWord.MakeMouse(mouseShiftControlCode, mouseShiftControlMask));
                Input::Get()->AppendBinding(&mouseShiftControlBinding, &input);

                mouseShiftControlAltMask = Shift | Control | Alt;
                mouseShiftControlAltCode = key.GetCode();
                mouseShiftControlAltBinding.CopyDword(
                    mouseShiftControlAltWord.MakeMouse(mouseShiftControlAltCode, mouseShiftControlAltMask));
                Input::Get()->AppendBinding(&mouseShiftControlAltBinding, &input);
            }
            unsigned int keyboardBaseMask, keyboardBaseCode;
            InputWord keyboardBaseWord, keyboardBaseBinding;
            unsigned int keyboardShiftMask, keyboardShiftCode;
            InputWord keyboardShiftWord, keyboardShiftBinding;
            unsigned int keyboardAltMask, keyboardAltCode;
            InputWord keyboardAltWord, keyboardAltBinding;
            unsigned int keyboardControlMask, keyboardControlCode;
            InputWord keyboardControlWord, keyboardControlBinding;
            unsigned int keyboardShiftAltMask, keyboardShiftAltCode;
            InputWord keyboardShiftAltWord, keyboardShiftAltBinding;
            unsigned int keyboardControlAltMask, keyboardControlAltCode;
            InputWord keyboardControlAltWord, keyboardControlAltBinding;
            unsigned int keyboardShiftControlMask, keyboardShiftControlCode;
            InputWord keyboardShiftControlWord, keyboardShiftControlBinding;
            unsigned int keyboardShiftControlAltMask, keyboardShiftControlAltCode;
            InputWord keyboardShiftControlAltWord, keyboardShiftControlAltBinding;
            if (deviceBits == KeyboardDevice)
            {
                keyboardBaseMask = 0;
                keyboardBaseCode = key.GetCode();
                keyboardBaseBinding.CopyDword(keyboardBaseWord.MakeKeyboard(keyboardBaseCode, keyboardBaseMask));
                Input::Get()->AppendBinding(&keyboardBaseBinding, &input);

                keyboardShiftMask = Shift;
                keyboardShiftCode = key.GetCode();
                keyboardShiftBinding.CopyDword(keyboardShiftWord.MakeKeyboard(keyboardShiftCode, keyboardShiftMask));
                Input::Get()->AppendBinding(&keyboardShiftBinding, &input);

                keyboardAltMask = Alt;
                keyboardAltCode = key.GetCode();
                keyboardAltBinding.CopyDword(keyboardAltWord.MakeKeyboard(keyboardAltCode, keyboardAltMask));
                Input::Get()->AppendBinding(&keyboardAltBinding, &input);

                keyboardControlMask = Control;
                keyboardControlCode = key.GetCode();
                keyboardControlBinding.CopyDword(
                    keyboardControlWord.MakeKeyboard(keyboardControlCode, keyboardControlMask));
                Input::Get()->AppendBinding(&keyboardControlBinding, &input);

                keyboardShiftAltMask = Shift | Alt;
                keyboardShiftAltCode = key.GetCode();
                keyboardShiftAltBinding.CopyDword(
                    keyboardShiftAltWord.MakeKeyboard(keyboardShiftAltCode, keyboardShiftAltMask));
                Input::Get()->AppendBinding(&keyboardShiftAltBinding, &input);

                keyboardControlAltMask = Control | Alt;
                keyboardControlAltCode = key.GetCode();
                keyboardControlAltBinding.CopyDword(
                    keyboardControlAltWord.MakeKeyboard(keyboardControlAltCode, keyboardControlAltMask));
                Input::Get()->AppendBinding(&keyboardControlAltBinding, &input);

                keyboardShiftControlMask = Shift | Control;
                keyboardShiftControlCode = key.GetCode();
                keyboardShiftControlBinding.CopyDword(
                    keyboardShiftControlWord.MakeKeyboard(keyboardShiftControlCode, keyboardShiftControlMask));
                Input::Get()->AppendBinding(&keyboardShiftControlBinding, &input);

                keyboardShiftControlAltMask = Shift | Control | Alt;
                keyboardShiftControlAltCode = key.GetCode();
                keyboardShiftControlAltBinding.CopyDword(
                    keyboardShiftControlAltWord.MakeKeyboard(keyboardShiftControlAltCode, keyboardShiftControlAltMask));
                Input::Get()->AppendBinding(&keyboardShiftControlAltBinding, &input);
            }
            return;
        }
        case AxisDevice:
        case GamepadDevice:
            Input::Get()->AppendBinding(&key, &input);
            return;
        }
        return;
    }
    Input::Get()->AppendBinding(&key, &input);
}

// FUNCTION: 0x00892DC0
void Eclipse::GroupedInputMappings::BindPairWithModifierVariants(const InputWord &firstKey, const InputWord &secondKey,
                                                                 const int &input, bool withModifiers)
{
    if (withModifiers)
    {
        const int deviceBits = firstKey.value & 0xf0000000;
        switch (deviceBits)
        {
        case KeyboardDevice:
        case MouseDevice: {
            // Each binding has its own address-taken code, mask and input words.
            unsigned int mouseBaseMask1, mouseBaseCode1, mouseBaseMask2, mouseBaseCode2;
            InputWord mouseBaseWord1, mouseBaseBinding1, mouseBaseWord2, mouseBaseBinding2;
            unsigned int mouseShiftMask1, mouseShiftCode1, mouseShiftMask2, mouseShiftCode2;
            InputWord mouseShiftWord1, mouseShiftBinding1, mouseShiftWord2, mouseShiftBinding2;
            unsigned int mouseAltMask1, mouseAltCode1, mouseAltMask2, mouseAltCode2;
            InputWord mouseAltWord1, mouseAltBinding1, mouseAltWord2, mouseAltBinding2;
            unsigned int mouseControlMask1, mouseControlCode1, mouseControlMask2, mouseControlCode2;
            InputWord mouseControlWord1, mouseControlBinding1, mouseControlWord2, mouseControlBinding2;
            unsigned int mouseShiftAltMask1, mouseShiftAltCode1, mouseShiftAltMask2, mouseShiftAltCode2;
            InputWord mouseShiftAltWord1, mouseShiftAltBinding1, mouseShiftAltWord2, mouseShiftAltBinding2;
            unsigned int mouseControlAltMask1, mouseControlAltCode1, mouseControlAltMask2, mouseControlAltCode2;
            InputWord mouseControlAltWord1, mouseControlAltBinding1, mouseControlAltWord2, mouseControlAltBinding2;
            unsigned int mouseShiftControlMask1, mouseShiftControlCode1, mouseShiftControlMask2, mouseShiftControlCode2;
            InputWord mouseShiftControlWord1, mouseShiftControlBinding1, mouseShiftControlWord2,
                mouseShiftControlBinding2;
            unsigned int mouseShiftControlAltMask1, mouseShiftControlAltCode1, mouseShiftControlAltMask2,
                mouseShiftControlAltCode2;
            InputWord mouseShiftControlAltWord1, mouseShiftControlAltBinding1, mouseShiftControlAltWord2,
                mouseShiftControlAltBinding2;
            if (deviceBits == MouseDevice)
            {
                mouseBaseMask2 = 0;
                mouseBaseCode2 = secondKey.GetCode();
                mouseBaseBinding2.CopyDword(mouseBaseWord2.MakeMouse(mouseBaseCode2, mouseBaseMask2));
                mouseBaseMask1 = 0;
                mouseBaseCode1 = firstKey.GetCode();
                mouseBaseBinding1.CopyDword(mouseBaseWord1.MakeMouse(mouseBaseCode1, mouseBaseMask1));
                Input::Get()->AppendBindingPair(&mouseBaseBinding1, &mouseBaseBinding2, &input);

                mouseShiftMask2 = Shift;
                mouseShiftCode2 = secondKey.GetCode();
                mouseShiftBinding2.CopyDword(mouseShiftWord2.MakeMouse(mouseShiftCode2, mouseShiftMask2));
                mouseShiftMask1 = Shift;
                mouseShiftCode1 = firstKey.GetCode();
                mouseShiftBinding1.CopyDword(mouseShiftWord1.MakeMouse(mouseShiftCode1, mouseShiftMask1));
                Input::Get()->AppendBindingPair(&mouseShiftBinding1, &mouseShiftBinding2, &input);

                mouseAltMask2 = Alt;
                mouseAltCode2 = secondKey.GetCode();
                mouseAltBinding2.CopyDword(mouseAltWord2.MakeMouse(mouseAltCode2, mouseAltMask2));
                mouseAltMask1 = Alt;
                mouseAltCode1 = firstKey.GetCode();
                mouseAltBinding1.CopyDword(mouseAltWord1.MakeMouse(mouseAltCode1, mouseAltMask1));
                Input::Get()->AppendBindingPair(&mouseAltBinding1, &mouseAltBinding2, &input);

                mouseControlMask2 = Control;
                mouseControlCode2 = secondKey.GetCode();
                mouseControlBinding2.CopyDword(mouseControlWord2.MakeMouse(mouseControlCode2, mouseControlMask2));
                mouseControlMask1 = Control;
                mouseControlCode1 = firstKey.GetCode();
                mouseControlBinding1.CopyDword(mouseControlWord1.MakeMouse(mouseControlCode1, mouseControlMask1));
                Input::Get()->AppendBindingPair(&mouseControlBinding1, &mouseControlBinding2, &input);

                mouseShiftAltMask2 = Shift | Alt;
                mouseShiftAltCode2 = secondKey.GetCode();
                mouseShiftAltBinding2.CopyDword(mouseShiftAltWord2.MakeMouse(mouseShiftAltCode2, mouseShiftAltMask2));
                mouseShiftAltMask1 = Shift | Alt;
                mouseShiftAltCode1 = firstKey.GetCode();
                mouseShiftAltBinding1.CopyDword(mouseShiftAltWord1.MakeMouse(mouseShiftAltCode1, mouseShiftAltMask1));
                Input::Get()->AppendBindingPair(&mouseShiftAltBinding1, &mouseShiftAltBinding2, &input);

                mouseControlAltMask2 = Control | Alt;
                mouseControlAltCode2 = secondKey.GetCode();
                mouseControlAltBinding2.CopyDword(
                    mouseControlAltWord2.MakeMouse(mouseControlAltCode2, mouseControlAltMask2));
                mouseControlAltMask1 = Control | Alt;
                mouseControlAltCode1 = firstKey.GetCode();
                mouseControlAltBinding1.CopyDword(
                    mouseControlAltWord1.MakeMouse(mouseControlAltCode1, mouseControlAltMask1));
                Input::Get()->AppendBindingPair(&mouseControlAltBinding1, &mouseControlAltBinding2, &input);

                mouseShiftControlMask2 = Shift | Control;
                mouseShiftControlCode2 = secondKey.GetCode();
                mouseShiftControlBinding2.CopyDword(
                    mouseShiftControlWord2.MakeMouse(mouseShiftControlCode2, mouseShiftControlMask2));
                mouseShiftControlMask1 = Shift | Control;
                mouseShiftControlCode1 = firstKey.GetCode();
                mouseShiftControlBinding1.CopyDword(
                    mouseShiftControlWord1.MakeMouse(mouseShiftControlCode1, mouseShiftControlMask1));
                Input::Get()->AppendBindingPair(&mouseShiftControlBinding1, &mouseShiftControlBinding2, &input);

                mouseShiftControlAltMask2 = Shift | Control | Alt;
                mouseShiftControlAltCode2 = secondKey.GetCode();
                mouseShiftControlAltBinding2.CopyDword(
                    mouseShiftControlAltWord2.MakeMouse(mouseShiftControlAltCode2, mouseShiftControlAltMask2));
                mouseShiftControlAltMask1 = Shift | Control | Alt;
                mouseShiftControlAltCode1 = firstKey.GetCode();
                mouseShiftControlAltBinding1.CopyDword(
                    mouseShiftControlAltWord1.MakeMouse(mouseShiftControlAltCode1, mouseShiftControlAltMask1));
                Input::Get()->AppendBindingPair(&mouseShiftControlAltBinding1, &mouseShiftControlAltBinding2, &input);
            }
            unsigned int keyboardBaseMask1, keyboardBaseCode1, keyboardBaseMask2, keyboardBaseCode2;
            InputWord keyboardBaseWord1, keyboardBaseBinding1, keyboardBaseWord2, keyboardBaseBinding2;
            unsigned int keyboardShiftMask1, keyboardShiftCode1, keyboardShiftMask2, keyboardShiftCode2;
            InputWord keyboardShiftWord1, keyboardShiftBinding1, keyboardShiftWord2, keyboardShiftBinding2;
            unsigned int keyboardAltMask1, keyboardAltCode1, keyboardAltMask2, keyboardAltCode2;
            InputWord keyboardAltWord1, keyboardAltBinding1, keyboardAltWord2, keyboardAltBinding2;
            unsigned int keyboardControlMask1, keyboardControlCode1, keyboardControlMask2, keyboardControlCode2;
            InputWord keyboardControlWord1, keyboardControlBinding1, keyboardControlWord2, keyboardControlBinding2;
            unsigned int keyboardShiftAltMask1, keyboardShiftAltCode1, keyboardShiftAltMask2, keyboardShiftAltCode2;
            InputWord keyboardShiftAltWord1, keyboardShiftAltBinding1, keyboardShiftAltWord2, keyboardShiftAltBinding2;
            unsigned int keyboardControlAltMask1, keyboardControlAltCode1, keyboardControlAltMask2,
                keyboardControlAltCode2;
            InputWord keyboardControlAltWord1, keyboardControlAltBinding1, keyboardControlAltWord2,
                keyboardControlAltBinding2;
            unsigned int keyboardShiftControlMask1, keyboardShiftControlCode1, keyboardShiftControlMask2,
                keyboardShiftControlCode2;
            InputWord keyboardShiftControlWord1, keyboardShiftControlBinding1, keyboardShiftControlWord2,
                keyboardShiftControlBinding2;
            unsigned int keyboardShiftControlAltMask1, keyboardShiftControlAltCode1, keyboardShiftControlAltMask2,
                keyboardShiftControlAltCode2;
            InputWord keyboardShiftControlAltWord1, keyboardShiftControlAltBinding1, keyboardShiftControlAltWord2,
                keyboardShiftControlAltBinding2;
            if (deviceBits == KeyboardDevice)
            {
                keyboardBaseMask2 = 0;
                keyboardBaseCode2 = secondKey.GetCode();
                keyboardBaseBinding2.CopyDword(keyboardBaseWord2.MakeKeyboard(keyboardBaseCode2, keyboardBaseMask2));
                keyboardBaseMask1 = 0;
                keyboardBaseCode1 = firstKey.GetCode();
                keyboardBaseBinding1.CopyDword(keyboardBaseWord1.MakeKeyboard(keyboardBaseCode1, keyboardBaseMask1));
                Input::Get()->AppendBindingPair(&keyboardBaseBinding1, &keyboardBaseBinding2, &input);

                keyboardShiftMask2 = Shift;
                keyboardShiftCode2 = secondKey.GetCode();
                keyboardShiftBinding2.CopyDword(
                    keyboardShiftWord2.MakeKeyboard(keyboardShiftCode2, keyboardShiftMask2));
                keyboardShiftMask1 = Shift;
                keyboardShiftCode1 = firstKey.GetCode();
                keyboardShiftBinding1.CopyDword(
                    keyboardShiftWord1.MakeKeyboard(keyboardShiftCode1, keyboardShiftMask1));
                Input::Get()->AppendBindingPair(&keyboardShiftBinding1, &keyboardShiftBinding2, &input);

                keyboardAltMask2 = Alt;
                keyboardAltCode2 = secondKey.GetCode();
                keyboardAltBinding2.CopyDword(keyboardAltWord2.MakeKeyboard(keyboardAltCode2, keyboardAltMask2));
                keyboardAltMask1 = Alt;
                keyboardAltCode1 = firstKey.GetCode();
                keyboardAltBinding1.CopyDword(keyboardAltWord1.MakeKeyboard(keyboardAltCode1, keyboardAltMask1));
                Input::Get()->AppendBindingPair(&keyboardAltBinding1, &keyboardAltBinding2, &input);

                keyboardControlMask2 = Control;
                keyboardControlCode2 = secondKey.GetCode();
                keyboardControlBinding2.CopyDword(
                    keyboardControlWord2.MakeKeyboard(keyboardControlCode2, keyboardControlMask2));
                keyboardControlMask1 = Control;
                keyboardControlCode1 = firstKey.GetCode();
                keyboardControlBinding1.CopyDword(
                    keyboardControlWord1.MakeKeyboard(keyboardControlCode1, keyboardControlMask1));
                Input::Get()->AppendBindingPair(&keyboardControlBinding1, &keyboardControlBinding2, &input);

                keyboardShiftAltMask2 = Shift | Alt;
                keyboardShiftAltCode2 = secondKey.GetCode();
                keyboardShiftAltBinding2.CopyDword(
                    keyboardShiftAltWord2.MakeKeyboard(keyboardShiftAltCode2, keyboardShiftAltMask2));
                keyboardShiftAltMask1 = Shift | Alt;
                keyboardShiftAltCode1 = firstKey.GetCode();
                keyboardShiftAltBinding1.CopyDword(
                    keyboardShiftAltWord1.MakeKeyboard(keyboardShiftAltCode1, keyboardShiftAltMask1));
                Input::Get()->AppendBindingPair(&keyboardShiftAltBinding1, &keyboardShiftAltBinding2, &input);

                keyboardControlAltMask2 = Control | Alt;
                keyboardControlAltCode2 = secondKey.GetCode();
                keyboardControlAltBinding2.CopyDword(
                    keyboardControlAltWord2.MakeKeyboard(keyboardControlAltCode2, keyboardControlAltMask2));
                keyboardControlAltMask1 = Control | Alt;
                keyboardControlAltCode1 = firstKey.GetCode();
                keyboardControlAltBinding1.CopyDword(
                    keyboardControlAltWord1.MakeKeyboard(keyboardControlAltCode1, keyboardControlAltMask1));
                Input::Get()->AppendBindingPair(&keyboardControlAltBinding1, &keyboardControlAltBinding2, &input);

                keyboardShiftControlMask2 = Shift | Control;
                keyboardShiftControlCode2 = secondKey.GetCode();
                keyboardShiftControlBinding2.CopyDword(
                    keyboardShiftControlWord2.MakeKeyboard(keyboardShiftControlCode2, keyboardShiftControlMask2));
                keyboardShiftControlMask1 = Shift | Control;
                keyboardShiftControlCode1 = firstKey.GetCode();
                keyboardShiftControlBinding1.CopyDword(
                    keyboardShiftControlWord1.MakeKeyboard(keyboardShiftControlCode1, keyboardShiftControlMask1));
                Input::Get()->AppendBindingPair(&keyboardShiftControlBinding1, &keyboardShiftControlBinding2, &input);

                keyboardShiftControlAltMask2 = Shift | Control | Alt;
                keyboardShiftControlAltCode2 = secondKey.GetCode();
                keyboardShiftControlAltBinding2.CopyDword(keyboardShiftControlAltWord2.MakeKeyboard(
                    keyboardShiftControlAltCode2, keyboardShiftControlAltMask2));
                keyboardShiftControlAltMask1 = Shift | Control | Alt;
                keyboardShiftControlAltCode1 = firstKey.GetCode();
                keyboardShiftControlAltBinding1.CopyDword(keyboardShiftControlAltWord1.MakeKeyboard(
                    keyboardShiftControlAltCode1, keyboardShiftControlAltMask1));
                Input::Get()->AppendBindingPair(&keyboardShiftControlAltBinding1, &keyboardShiftControlAltBinding2,
                                                &input);
            }
            return;
        }
        case AxisDevice:
        case GamepadDevice:
            Input::Get()->AppendBindingPair(&firstKey, &secondKey, &input);
            return;
        }
        return;
    }
    Input::Get()->AppendBindingPair(&firstKey, &secondKey, &input);
}

// FUNCTION: 0x008937D0
void Eclipse::GroupedInputMappings::AddBinding(const InputWord &key, const int &input)
{
    Input::Get()->AppendBinding(&key, &input);
}

// FUNCTION: 0x008937F0
void Eclipse::GroupedInputMappings::AddBindingPair(const InputWord &key1, const InputWord &key2, const int &input)
{
    Input::Get()->AppendBindingPair(&key1, &key2, &input);
}

// FUNCTION: 0x00893810
InputWord Eclipse::GroupedInputMappings::GroupedInputs::GetKeyWord(int slot)
{
    if (slot == 0)
    {
        return keyWord0;
    }
    return keyWord1;
}

// FUNCTION: 0x00893840
bool Eclipse::GroupedInputMappings::GroupedInputs::IsKeyValid(InputWord *key)
{
    bool ok = !anyMappingValid;
    unsigned int i = 0;
    for (; i < firstKeyMappings.size(); i++)
    {
        unsigned char r;
        if (firstKeyMappings[i].isMapper)
        {
            r = InputMapper::Get()->IsKeyValidForEntry(firstKeyMappings[i].index, key);
        }
        else
        {
            r = Input::Get()->IsKeyValidForBinding(&firstKeyMappings[i].index, key);
        }
        if (anyMappingValid)
        {
            ok = ok || r;
        }
        else
        {
            ok = ok && r;
        }
    }
    i = 0;
    for (; i < secondKeyMappings.size(); i++)
    {
        unsigned char r;
        if (secondKeyMappings[i].isMapper)
        {
            r = InputMapper::Get()->IsKeyValidForEntry(secondKeyMappings[i].index, key);
        }
        else
        {
            r = Input::Get()->IsKeyValidForBinding(&secondKeyMappings[i].index, key);
        }
        if (anyMappingValid)
        {
            ok = ok || r;
        }
        else
        {
            ok = ok && r;
        }
    }
    return ok;
}

// FUNCTION: 0x00893A40
void Eclipse::GroupedInputMappings::GroupedInputs::SetKey(const InputWord &word, int slot)
{
    keysToSave |= 1u << slot;
    ECBase::ECDynArray<Mapping> *mappings = &firstKeyMappings;
    StringAttr *attr = &primaryMappedKey;
    InputWord *keyWord = &keyWord0;

    if (slot == 1)
    {
        mappings = &secondKeyMappings;
        attr = &secondaryMappedKey;
        keyWord = &keyWord1;
    }

    for (unsigned int i = 0; i < mappings->size(); ++i)
    {
        if ((*mappings)[i].isMapper)
        {
            InputMapper::Get()->SetMappingValue((*mappings)[i].index, &word);
        }
        else
        {
            Input::Get()->Bind(&(*mappings)[i].index, &word);
        }
    }

    *keyWord = word;
    attr->Set(word.ToDisplayText());
}

// FUNCTION: 0x00893BA0
ECBase::ECString Eclipse::GroupedInputMappings::TakeKey(InputWord *key)
{
    ECBase::ECString result(L"");
    if (key->value == 0)
        return result;
    for (unsigned int i = 0; i < actions.size(); ++i)
    {
        unsigned int slot = 0;
        do
        {
            if (actions[i]->GetKeyWord(slot).value == key->value)
            {
                InputWord none;
                none.value = 0;
                actions[i]->SetKey(none, slot);
                result = actions[i]->GetName();
            }
            ++slot;
        } while (slot <= 1);
    }
    attrMap.NotifyObservers();
    return result;
}

// FUNCTION: 0x00893D70
void Eclipse::GroupedInputMappings::ClearKeys()
{
    unsigned int i = 0;
    while (i < actions.size())
    {
        InputWord none;
        none.value = 0;
        actions[i]->SetKey(none, 0);
        none.value = 0;
        actions[i]->SetKey(none, 1);
        ++i;
    }
    attrMap.NotifyObservers();
}

// FUNCTION: 0x00893E20 ECBase::ECDynArray<Eclipse::GroupedInputMappings::GroupedInputs *>::Back

// FUNCTION: 0x00893E80
Eclipse::GroupedInputMappings::GroupedInputs::~GroupedInputs()
{
    SmartData::IAttribute *attr = this;
    RemoveNamedMember(attr, L"Description");
    RemoveNamedMember(attr, L"PrimaryMappedKey");
    RemoveNamedMember(attr, L"SecondaryMappedKey");
    RemoveNamedMember(attr, L"RemappingPrimary");
    RemoveNamedMember(attr, L"RemappingSecondary");
}

// FUNCTION: 0x00894080 [thunk]:Eclipse::GroupedInputMappings::GroupedInputs::`vector deleting destructor'

// FUNCTION: 0x00894090 [thunk]:Eclipse::GroupedInputMappings::GroupedInputs::`vector deleting destructor'

// FUNCTION: 0x008940A0 [thunk]:Eclipse::GroupedInputMappings::GroupedInputs::`vector deleting destructor'

// FUNCTION: 0x008940B0 Eclipse::GroupedInputMappings::GroupedInputs::`scalar deleting destructor'

// FUNCTION: 0x008940D0 ECBase::ECDynArray<Eclipse::GroupedInputMappings::Mapping>::ECDynArray

// FUNCTION: 0x00894140
Eclipse::GroupedInputMappings::GroupedInputs::GroupedInputs(const ECBase::ECString &p, const LocString &text,
                                                            bool valid, bool hidden)
    : remappingPrimary(false), remappingSecondary(false), description(*text.GetText()),
      primaryMappedKey(ECBase::ECString()), secondaryMappedKey(ECBase::ECString()), firstKeyMappings(0),
      secondKeyMappings(0), keyWord0(InputWord::Unbound()), keyWord1(InputWord::Unbound()), anyMappingValid(valid),
      hiddenFromIni(hidden), name(p), keysToSave(0)
{
    description.Set(*text.GetText());
    RegisterNamedMember(this, L"Description", &description);
    RegisterNamedMember(this, L"PrimaryMappedKey", &primaryMappedKey);
    RegisterNamedMember(this, L"SecondaryMappedKey", &secondaryMappedKey);
    RegisterNamedMember(this, L"RemappingPrimary", &remappingPrimary);
    RegisterNamedMember(this, L"RemappingSecondary", &remappingSecondary);
}

// FUNCTION: 0x00894490
void Eclipse::GroupedInputMappings::GroupedInputs::AddMapperEntries(const unsigned int *first,
                                                                    const unsigned int *second)
{
    Mapping m;
    m.index = *first;
    m.isMapper = true;
    firstKeyMappings.push_back(m);
    m.index = *second;
    m.isMapper = true;
    secondKeyMappings.push_back(m);
}

// FUNCTION: 0x008944E0
void Eclipse::GroupedInputMappings::GroupedInputs::AddInputBindingEntries(const unsigned int *index0,
                                                                          const unsigned int *index1)
{
    Mapping m;
    m.index = *index0;
    m.isMapper = false;
    firstKeyMappings.push_back(m);
    m.index = *index1;
    m.isMapper = false;
    secondKeyMappings.push_back(m);
}

// FUNCTION: 0x00894530
void Eclipse::GroupedInputMappings::AddAction(const ECBase::ECString &key, const LocString &desc, bool valid,
                                              bool hidden)
{
    SmartData::IAttribute &members = attrMap;
    if (!members.HasMember(members.GetMemberId(&key)))
    {
        actions.Add(new GroupedInputs(key, desc, valid, hidden));
        SmartData::IAttribute *member = actions.Back();
        unsigned int crc = Crc32Wide(key.c_str(), key.size());
        members.AddMember(crc, member);
        members.SetMemberName(&key, crc);
    }
}

// FUNCTION: 0x00894630
Eclipse::GroupedInputMappings::GroupedInputs *Eclipse::GroupedInputMappings::GetAction(ECBase::ECString key)
{
    SmartData::IAttribute *attribute = &attrMap;
    if (!attribute->HasMember(attribute->GetMemberId(&key)))
    {
        AddAction(key, LocString(L"<<ERROR: Uninitialized Mapping Label>>"), false, false);
    }
    return dynamic_cast<GroupedInputs *>(attribute->FindMemberByName(key));
}

// FUNCTION: 0x00894710
ECBase::ECString *Eclipse::GroupedInputMappings::GetKeyText(const ECBase::ECString &name)
{
    GroupedInputs *g = GetAction(name);
    ECBase::ECString *p = g->primaryMappedKey.GetValueAddress();
    if (p->empty())
    {
        p = g->secondaryMappedKey.GetValueAddress();
        if (p->empty())
        {
            static ECBase::ECString s_noKeyMappedText(*LocString(0x61727).GetText());
            p = &s_noKeyMappedText;
        }
    }
    return p;
}

// FUNCTION: 0x008947F0
bool Eclipse::GroupedInputMappings::HandleMessage(const EnableKeyRemappingMessage &msg)
{
    const EnableKeyRemappingMessage *m = &msg;
    InputMapper::Get()->remapping = 1;
    name = m->name;
    if (m->bindingSlot == 0)
    {
        GetAction(name)->remappingPrimary.Set(true);
        return true;
    }
    if (m->bindingSlot == 1)
    {
        GetAction(name)->remappingSecondary.Set(true);
        return true;
    }
    return true;
}

// FUNCTION: 0x00894880
bool Eclipse::GroupedInputMappings::HandleMessage(const DisableKeyRemappingMessage &msg)
{
    GetAction(name)->remappingPrimary.Set(false);
    GetAction(name)->remappingSecondary.Set(false);
    InputMapper::Get()->remapping = 0;
    name.Assign(L"");
    return true;
}

// FUNCTION: 0x008948F0 MessageRegistry::RegisterHandler<Eclipse::GroupedInputMappings,EnableKeyRemappingMessage,{Eclipse::GroupedInputMappings::HandleMessage,0}>

// FUNCTION: 0x00894970 MessageRegistry::RegisterHandler<Eclipse::GroupedInputMappings,DisableKeyRemappingMessage,{Eclipse::GroupedInputMappings::HandleMessage,0}>

// FUNCTION: 0x008949F0
Eclipse::GroupedInputMappings::~GroupedInputMappings()
{
    SmartData::IAttribute *attr = this;
    RemoveNamedMember(attr, L"RemappingError");
    RemoveNamedMember(attr, L"Mappings");
    ClearTokenObject(L"InputMappings");
    attrMap.GetValueAddress()->clear();
    actions.DeleteAll(false);
}

// FUNCTION: 0x00894B70
inline Messages::ClassInfo *Eclipse::GroupedInputMappings::GetClassInfo()
{
    return StaticClassInfo();
}

// FUNCTION: 0x00894B80 [thunk]:Eclipse::GroupedInputMappings::`vector deleting destructor'

// FUNCTION: 0x00894B90 [thunk]:Eclipse::GroupedInputMappings::`vector deleting destructor'

// FUNCTION: 0x00894BA0 [thunk]:Eclipse::GroupedInputMappings::`vector deleting destructor'

// FUNCTION: 0x00894BB0
void Eclipse::GroupedInputMappings::AddMapping(const ECBase::ECString &name, InputWord *state,
                                               const ECBase::ECString &text, const bool &flag)
{
    InputWord key;
    key.value = 0;
    unsigned int first = InputMapper::Get()->AddEntry(&key, state, &text, &flag);
    InputWord second;
    second.value = 0;
    second.value = InputMapper::Get()->AddEntry(&second, state, &text, &flag);
    GetAction(name)->AddMapperEntries(&first, &second.value);
}

// FUNCTION: 0x00894C40
void Eclipse::GroupedInputMappings::AddInputMapping(const ECBase::ECString &name, const int &input)
{
    InputWord first;
    first.value = 0;
    first.value = Input::Get()->AppendBinding(&first, &input);
    InputWord second;
    second.value = 0;
    second.value = Input::Get()->AppendBinding(&second, &input);
    GetAction(name)->AddInputBindingEntries(&first.value, &second.value);
}

// FUNCTION: 0x00894CC0
bool Eclipse::GroupedInputMappings::SetKey(const ECBase::ECString &key, InputWord *id, int value, bool flag)
{
    GroupedInputs *g = GetAction(key);
    if (g->IsKeyValid(id))
    {
        ECBase::ECString keyName = TakeKey(id);
        g->SetKey(*id, value);
        if (flag)
        {
            if (keyName == L"" || keyName == key)
            {
                attrString.Set(*LocString(0x5eab4).GetText());
            }
            else
            {
                GroupedInputs *g2 = GetAction(keyName);
                attrString.Set(*g2->description.GetValueAddress() + L" " + *LocString(0x5eab5).GetText());
            }
        }
        return true;
    }
    return false;
}

// FUNCTION: 0x00894ED0
bool Eclipse::GroupedInputMappings::HandleMessage(const RawInputMessage &message)
{
    if (name != L"")
    {
        InputWord word;
        word.value = message.inputWord;
        InputWord param = word.StripModifiers();
        if (param.value != InputWord().MakeMouse(0xd, 0)->value)
        {
            if (param.value != InputWord().MakeMouse(0xc, 0)->value)
            {
                if (param.value != InputWord().MakeKeyboard(0xdb, 0)->value)
                {
                    if (param.value != InputWord().MakeKeyboard(0xdc, 0)->value)
                    {
                        if (param.value != InputWord().MakeKeyboard(0xdd, 0)->value)
                        {
                            if (SetKey(name, &word, GetAction(name)->remappingPrimary.Get() == 0, true))
                            {
                                DisableKeyRemappingMessage msg;
                                HandleMessage(msg);
                            }
                        }
                    }
                }
            }
        }
    }
    return true;
}

// FUNCTION: 0x00895090 MessageRegistry::RegisterHandler<Eclipse::GroupedInputMappings,RawInputMessage,{Eclipse::GroupedInputMappings::HandleMessage,0}>

// FUNCTION: 0x00895110 Eclipse::GroupedInputMappings::`scalar deleting destructor'

// FUNCTION: 0x00895130
SmartData::Attribute<ECBase::ECHashMap<unsigned int, SmartData::IAttribute *, ECBase::ECHashParams<unsigned int> >,
                     SmartData::NamedMemberLookup>::Attribute(const Attribute &other)
    : InternalStorage<ECBase::ECHashMap<unsigned int, SmartData::IAttribute *, ECBase::ECHashParams<unsigned int> > >(
          other.value)
{
}

// FUNCTION: 0x008951B0 Eclipse::GroupedInputMappings::GroupedInputMappings(const Eclipse::GroupedInputMappings &)

// FUNCTION: 0x00895270
void Eclipse::GroupedInputMappings::RegisterMessageHandlers()
{
    MessageRegistry::Get()
        ->RegisterHandler<Eclipse::GroupedInputMappings, RawInputMessage,
                          &Eclipse::GroupedInputMappings::HandleMessage>();
    MessageRegistry::Get()
        ->RegisterHandler<Eclipse::GroupedInputMappings, EnableKeyRemappingMessage,
                          &Eclipse::GroupedInputMappings::HandleMessage>();
    MessageRegistry::Get()
        ->RegisterHandler<Eclipse::GroupedInputMappings, DisableKeyRemappingMessage,
                          &Eclipse::GroupedInputMappings::HandleMessage>();
}

// FUNCTION: 0x008952A0
SmartData::SmartObject *Eclipse::GroupedInputMappings::Clone()
{
    return new GroupedInputMappings(*this);
}

// FUNCTION: 0x00895310
void Eclipse::GroupedInputMappings::RegisterClass()
{
    if (StaticClassInfo()->id == -1)
    {
        SmartData::SmartObject::RegisterClass();
        Eclipse::GroupedInputMappings::RegisterMessageHandlers();
    }
}

// FUNCTION: 0x00895330
Eclipse::GroupedInputMappings::GroupedInputMappings()
    : attrMap(ECBase::ECHashMap<unsigned int, SmartData::IAttribute *, ECBase::ECHashParams<unsigned int> >()),
      attrString(ECBase::ECString()), actions(0)
{
    SmartData::TokenManager::Get()->RegisterToken(L"InputMappings", this);
    AddNamedMember(L"Mappings", &attrMap);
    AddNamedMember(L"RemappingError", &attrString);
    if (StaticClassInfo()->id == -1)
    {
        SmartData::SmartObject::RegisterClass();
        Eclipse::GroupedInputMappings::RegisterMessageHandlers();
    }
}

// FUNCTION: 0x00895580
void Eclipse::GroupedInputMappings::LoadFromConfig(const ECBase::ECString &fileName)
{
    IniFile ini;
    for (unsigned int i = 0; i < actions.size(); ++i)
    {
        if (!actions[i]->hiddenFromIni)
        {
            ECBase::ECString val0(L"");
            ECBase::ECString val1(L"");
            unsigned int missing = 0;
            if (ini.ReadIniString(val0, fileName, L"Key Bindings", actions[i]->GetName() + L"_0"))
            {
                TakeKey(InputWord().Parse(&val0));
                actions[i]->SetKey(*InputWord().Parse(&val0), 0);
            }
            else
            {
                missing = 1;
            }
            if (ini.ReadIniString(val1, fileName, L"Key Bindings", actions[i]->GetName() + L"_1"))
            {
                TakeKey(InputWord().Parse(&val1));
                actions[i]->SetKey(*InputWord().Parse(&val1), 1);
            }
            else
            {
                missing |= 2;
            }
            GroupedInputs *g = actions[i];
            g->keysToSave = missing;
        }
    }
}

// FUNCTION: 0x00895980
void Eclipse::GroupedInputMappings::SaveToConfig(const ECBase::ECString &fileName)
{
    IniFile ini;
    bool wrote = false;
    for (unsigned int i = 0; i < actions.size(); ++i)
    {
        if (!actions[i]->hiddenFromIni)
        {
            InputWord key0 = actions[i]->GetKeyWord(0);
            InputWord key1 = actions[i]->GetKeyWord(1);
            unsigned int keys = actions[i]->keysToSave;
            if (keys & 1)
            {
                ini.WriteIniString(key0.ToIniText(), fileName, L"Key Bindings", actions[i]->GetName() + L"_0");
                wrote = true;
            }
            if (keys & 2)
            {
                ini.WriteIniString(key1.ToIniText(), fileName, L"Key Bindings", actions[i]->GetName() + L"_1");
                wrote = true;
            }
            actions[i]->keysToSave = 0;
        }
    }
    if (EclipseGame::Get() != 0 && wrote)
    {
        EclipseGame::Get()->GetOnlineFeatures()->SendOnlineTelemetry(0x47414d45, 0x474b4d43, ECBase::ECString(L"1"), 0);
    }
}

// FUNCTION: 0x00895DC0
Eclipse::GroupedInputMappings *Eclipse::GroupedInputMappings::Get()
{
    if (g_groupedInputMappings == 0)
    {
        g_groupedInputMappings = new GroupedInputMappings();
    }
    return g_groupedInputMappings;
}
