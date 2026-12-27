#pragma once
#include "Port/Input.h"
#include "Port/Window.h"
#include <windows.h>
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>

namespace dao { namespace port { namespace input {
static_assert(DIK_SYSRQ == printScreen && DIMOFS_BUTTON0 == firstButton, "Keep saved PC bindings compatible");

class WindowsDevices final : public Devices
{
    IDirectInput8W *system = nullptr;
    IDirectInputDevice8W *keyboard = nullptr;
    IDirectInputDevice8W *mouse = nullptr;
    std::vector<DIDEVICEOBJECTDATA> buffer;

    IDirectInputDevice8W *get(Device device) const
    {
        return device == Device::Keyboard ? keyboard : mouse;
    }
    static Result status(HRESULT hr)
    {
        if (SUCCEEDED(hr))
            return Result::Ready;
        return hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED ? Result::Lost : Result::Failed;
    }
    bool configure(HWND window, REFGUID guid, const DIDATAFORMAT &format, IDirectInputDevice8W **out)
    {
        DIPROPDWORD size{};
        size.diph.dwSize = sizeof(size);
        size.diph.dwHeaderSize = sizeof(size.diph);
        size.diph.dwHow = DIPH_DEVICE;
        size.dwData = 1024;
        return SUCCEEDED(system->CreateDevice(guid, out, nullptr)) &&
               SUCCEEDED((*out)->SetDataFormat(&format)) &&
               SUCCEEDED((*out)->SetCooperativeLevel(window, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND)) &&
               SUCCEEDED((*out)->SetProperty(DIPROP_BUFFERSIZE, &size.diph));
    }
    static void release(IDirectInputDevice8W *device)
    {
        if (device)
        {
            device->Unacquire();
            device->Release();
        }
    }
    WindowsDevices() = default;

  public:
    WindowsDevices(const WindowsDevices &) = delete;
    WindowsDevices &operator=(const WindowsDevices &) = delete;
    ~WindowsDevices() override
    {
        release(keyboard);
        release(mouse);
        if (system)
            system->Release();
    }
    static Capture open(window::Surface surface)
    {
        const auto window = static_cast<HWND>(surface);
        if (!window)
            return {};
        std::unique_ptr<WindowsDevices> input(new WindowsDevices);
        if (FAILED(::DirectInput8Create(::GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                                        reinterpret_cast<void **>(&input->system), nullptr)) ||
            !input->configure(window, GUID_SysKeyboard, c_dfDIKeyboard, &input->keyboard) ||
            !input->configure(window, GUID_SysMouse, c_dfDIMouse2, &input->mouse))
            return {};
        return Capture(input.release());
    }
    bool acquire(Device device) override { return SUCCEEDED(get(device)->Acquire()); }
    void discard(Device device) override
    {
        DWORD count = INFINITE;
        get(device)->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), nullptr, &count, 0);
    }
    Result snapshot(Keys &keys) override
    {
        BYTE bytes[256]{};
        const auto result = status(keyboard->GetDeviceState(sizeof(bytes), bytes));
        if (result == Result::Ready)
            for (unsigned i = 0; i < keys.size(); ++i)
                keys[i] = (bytes[i] & 0x80) != 0;
        return result;
    }
    Result snapshot(Buttons &buttons) override
    {
        DIMOUSESTATE2 state{};
        const auto result = status(mouse->GetDeviceState(sizeof(state), &state));
        if (result == Result::Ready)
            for (unsigned i = 0; i < buttons.size(); ++i)
                buttons[i] = (state.rgbButtons[i] & 0x80) != 0;
        return result;
    }

    Result read(Device device, Changes &changes) override
    {
        changes.clear();
        DWORD count = INFINITE;
        auto *source = get(device);
        auto result = status(source->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), nullptr, &count, DIGDD_PEEK));
        if (result != Result::Ready || !count)
            return result;
        buffer.resize(count);
        result = status(source->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), buffer.data(), &count, 0));
        if (result != Result::Ready)
            return result;

        changes.reserve(count);
        for (DWORD i = 0; i < count; ++i)
        {
            const auto &record = buffer[i];
            const Stamp stamp{record.dwTimeStamp, record.dwSequence};
            const unsigned offset = record.dwOfs;
            const int value = static_cast<int>(record.dwData);
            const int down = (value & 0x80) != 0;
            if (device == Device::Keyboard)
                changes.push_back({Control::Key, offset, down, stamp});
            else if (offset == DIMOFS_X)
                changes.push_back({Control::Horizontal, 0, value, stamp});
            else if (offset == DIMOFS_Y)
                changes.push_back({Control::Vertical, 0, value, stamp});
            else if (offset == DIMOFS_Z)
                changes.push_back({Control::Wheel, 0, value / WHEEL_DELTA, stamp});
            else if (offset >= DIMOFS_BUTTON0 && offset <= DIMOFS_BUTTON7)
                changes.push_back({Control::Button, offset - firstButton, down, stamp});
        }
        return Result::Ready;
    }
};

inline Capture open(window::Surface surface)
{
    return WindowsDevices::open(surface);
}
}}} // namespace dao::port::input
