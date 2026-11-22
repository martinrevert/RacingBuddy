#include "core/input_manager.hpp"

#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>

#include <cstdio>
#include <cstring>

namespace rb {
namespace {

[[nodiscard]] std::string GuidToString(const GUID& g) {
    char buf[64];
    std::snprintf(buf, sizeof(buf),
                  "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  static_cast<unsigned long>(g.Data1),
                  g.Data2, g.Data3,
                  g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return std::string(buf);
}

[[nodiscard]] std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr || wstr[0] == L'\0') return "";
    const int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return "";
    std::string out(static_cast<std::size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

InputManager::~InputManager() {
    Shutdown();
}

void InputManager::Initialize(HWND hwnd) {
    Shutdown();
    hwnd_ = hwnd;
    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION,
                                  IID_IDirectInput8W, reinterpret_cast<void**>(&directInput_), nullptr))) {
        directInput_ = nullptr;
        return;
    }
    RefreshDevices();
}

void InputManager::Shutdown() {
    std::lock_guard<std::mutex> lock(devicesMutex_);
    for (auto& j : joysticks_) {
        if (j.device) {
            j.device->Unacquire();
            j.device->Release();
            j.device = nullptr;
        }
    }
    joysticks_.clear();
    if (directInput_) {
        directInput_->Release();
        directInput_ = nullptr;
    }
}

BOOL CALLBACK InputManager::EnumJoysticksCallback(const void* pdidInstance, void* pContext) {
    auto* self = reinterpret_cast<InputManager*>(pContext);
    const auto* inst = reinterpret_cast<const DIDEVICEINSTANCEW*>(pdidInstance);
    if (!self || !self->directInput_ || !inst) {
        return DIENUM_CONTINUE;
    }

    IDirectInputDevice8W* dev = nullptr;
    if (FAILED(self->directInput_->CreateDevice(inst->guidInstance, &dev, nullptr)) || !dev) {
        return DIENUM_CONTINUE;
    }

    if (FAILED(dev->SetDataFormat(&c_dfDIJoystick2))) {
        dev->Release();
        return DIENUM_CONTINUE;
    }

    // DISCL_BACKGROUND | DISCL_NONEXCLUSIVE allows reading wheel buttons while iRacing is focused
    const HRESULT coopHr = self->hwnd_
                               ? dev->SetCooperativeLevel(self->hwnd_, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)
                               : DI_OK;
    if (FAILED(coopHr)) {
        dev->Release();
        return DIENUM_CONTINUE;
    }

    dev->Acquire();

    JoystickDevice entry{};
    entry.guidString = GuidToString(inst->guidInstance);
    entry.productName = WideToUtf8(inst->tszProductName);
    entry.device = dev;
    self->joysticks_.push_back(std::move(entry));

    return DIENUM_CONTINUE;
}

void InputManager::RefreshDevices() {
    std::lock_guard<std::mutex> lock(devicesMutex_);
    for (auto& j : joysticks_) {
        if (j.device) {
            j.device->Unacquire();
            j.device->Release();
            j.device = nullptr;
        }
    }
    joysticks_.clear();

    if (!directInput_) return;
    directInput_->EnumDevices(DI8DEVCLASS_GAMECTRL,
                              reinterpret_cast<LPDIENUMDEVICESCALLBACKW>(&InputManager::EnumJoysticksCallback),
                              this,
                              DIEDFL_ATTACHEDONLY);
}

std::vector<ConnectedJoystickInfo> InputManager::GetConnectedJoysticks() const {
    std::lock_guard<std::mutex> lock(devicesMutex_);
    std::vector<ConnectedJoystickInfo> list;
    list.reserve(joysticks_.size());
    for (const auto& j : joysticks_) {
        list.push_back(ConnectedJoystickInfo{j.guidString, j.productName});
    }
    return list;
}

void InputManager::PollAllJoysticks() {
    std::lock_guard<std::mutex> lock(devicesMutex_);
    for (auto& j : joysticks_) {
        j.prevButtons = j.currentButtons;
        if (!j.device) continue;

        HRESULT hr = j.device->Poll();
        if (FAILED(hr)) {
            hr = j.device->Acquire();
            if (SUCCEEDED(hr)) {
                hr = j.device->Poll();
            }
        }

        DIJOYSTATE2 state{};
        if (SUCCEEDED(hr) && SUCCEEDED(j.device->GetDeviceState(sizeof(DIJOYSTATE2), &state))) {
            for (std::size_t b = 0; b < 128; ++b) {
                j.currentButtons[b] = (state.rgbButtons[b] & 0x80) != 0;
            }
        } else {
            j.currentButtons.fill(false);
        }
    }
}

bool InputManager::IsModifierKeyVk(int vk) noexcept {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
           vk == VK_LWIN || vk == VK_RWIN;
}

bool InputManager::IsKeyboardBindingDown(const InputBinding& binding) noexcept {
    if (binding.kind != InputDeviceKind::Keyboard || binding.virtualKey <= 0) {
        return false;
    }

    const bool keyDown = (GetAsyncKeyState(binding.virtualKey) & 0x8000) != 0;
    if (!keyDown) return false;

    const bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool altDown = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

    return (ctrlDown == binding.ctrl) &&
           (altDown == binding.alt) &&
           (shiftDown == binding.shift);
}

bool InputManager::IsBindingHeld(const InputBinding& binding) const noexcept {
    if (binding.kind == InputDeviceKind::Keyboard) {
        return IsKeyboardBindingDown(binding);
    }
    if (binding.kind == InputDeviceKind::GamepadJoystick &&
        binding.buttonIndex >= 0 && binding.buttonIndex < 128) {
        std::lock_guard<std::mutex> lock(devicesMutex_);
        for (const auto& j : joysticks_) {
            if (j.guidString == binding.deviceGuid ||
                (!binding.deviceName.empty() && j.productName == binding.deviceName)) {
                return j.currentButtons[static_cast<std::size_t>(binding.buttonIndex)];
            }
        }
    }
    return false;
}

void InputManager::BeginCaptureSnapshot() {
    PollAllJoysticks();
    for (int vk = 0; vk < 256; ++vk) {
        captureInitialKeys_[static_cast<std::size_t>(vk)] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
}

bool InputManager::PollCaptureBinding(InputBinding& outBinding, bool& outCancelled) {
    outCancelled = false;
    PollAllJoysticks();

    // 1. Check newly pressed steering wheel / joystick buttons
    {
        std::lock_guard<std::mutex> lock(devicesMutex_);
        for (const auto& j : joysticks_) {
            for (std::size_t b = 0; b < 128; ++b) {
                if (j.currentButtons[b] && !j.prevButtons[b]) {
                    outBinding = InputBinding{};
                    outBinding.kind = InputDeviceKind::GamepadJoystick;
                    outBinding.deviceGuid = j.guidString;
                    outBinding.deviceName = j.productName;
                    outBinding.buttonIndex = static_cast<int>(b);
                    return true;
                }
            }
        }
    }

    // 2. Check newly pressed non-modifier keyboard key (ignore mouse clicks VK_LBUTTON..VK_XBUTTON2)
    for (int vk = 0x08; vk < 0xF0; ++vk) {
        if (IsModifierKeyVk(vk)) continue;
        const bool downNow = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool wasDown = captureInitialKeys_[static_cast<std::size_t>(vk)];
        captureInitialKeys_[static_cast<std::size_t>(vk)] = downNow;

        if (downNow && !wasDown) {
            if (vk == VK_ESCAPE) {
                outCancelled = true;
                return false;
            }
            outBinding = InputBinding{};
            outBinding.kind = InputDeviceKind::Keyboard;
            outBinding.virtualKey = vk;
            outBinding.ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            outBinding.alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            outBinding.shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
            return true;
        }
    }

    return false;
}

ActionPollResult InputManager::PollActions(const AppSettings& settings) {
    PollAllJoysticks();

    ActionPollResult res{};
    const bool hudToggleDown = IsBindingHeld(settings.toggleHudBinding);
    const bool hudEditDown = IsBindingHeld(settings.toggleHudEditBinding);
    const bool pttDown = IsBindingHeld(settings.pushToTalkBinding);

    res.toggleHudPressed = hudToggleDown && !prevHudToggleHeld_;
    res.toggleHudEditPressed = hudEditDown && !prevHudEditHeld_;
    res.pushToTalkHeld = pttDown;

    prevHudToggleHeld_ = hudToggleDown;
    prevHudEditHeld_ = hudEditDown;
    pttHeldAtomic_.store(pttDown, std::memory_order_release);
    return res;
}

} // namespace rb
