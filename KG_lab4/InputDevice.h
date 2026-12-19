#pragma once

#include "includes.h"
#include "Keys.h"

class InputDevice {
 public:
  struct MouseMoveEventArgs {
    POINT Position{};
    POINT Offset{};
    int WheelDelta = 0;
  };

  class MouseMoveEvent {
   public:
    template <typename Callback>
    void AddLambda(Callback&& callback) {
      m_callbacks.emplace_back(std::forward<Callback>(callback));
    }

    void Broadcast(const MouseMoveEventArgs& args) const {
      for (const auto& callback : m_callbacks) {
        if (callback) callback(args);
      }
    }

   private:
    std::vector<std::function<void(const MouseMoveEventArgs&)>> m_callbacks;
  };

  InputDevice() = default;
  InputDevice(const InputDevice&) = delete;
  InputDevice& operator=(const InputDevice&) = delete;

  ~InputDevice() { UnregisterRawInput(); }

  bool Initialize(HWND hwnd) noexcept {
    if (!hwnd) return false;
    if (m_registered) return m_hwnd == hwnd;

    RAWINPUTDEVICE devices[2]{};
    devices[0].usUsagePage = 0x01;
    devices[0].usUsage = 0x06;
    devices[0].hwndTarget = hwnd;
    devices[1].usUsagePage = 0x01;
    devices[1].usUsage = 0x02;
    devices[1].hwndTarget = hwnd;

    if (!RegisterRawInputDevices(devices, 2, sizeof(RAWINPUTDEVICE)))
      return false;

    m_hwnd = hwnd;
    m_registered = true;
    return true;
  }

  void ProcessMessage(HWND hwnd, UINT message, WPARAM, LPARAM lParam) noexcept {
    if (message == WM_KILLFOCUS) {
      m_pressedKeys.clear();
      return;
    }

    if (message != WM_INPUT) return;

    try {
      ProcessRawInput(hwnd, reinterpret_cast<HRAWINPUT>(lParam));
    } catch (...) {
    }
  }

  bool IsKeyDown(Keys key) const noexcept {
    return m_pressedKeys.find(key) != m_pressedKeys.end();
  }

  bool IsKeyDown(int virtualKey) const noexcept {
    return IsKeyDown(static_cast<Keys>(virtualKey));
  }

  void AddPressedKey(Keys key) { m_pressedKeys.insert(key); }
  void RemovePressedKey(Keys key) { m_pressedKeys.erase(key); }

  POINT MousePosition{};
  POINT MouseOffset{};
  int MouseWheelDelta = 0;
  MouseMoveEvent MouseMove;

 private:
  void ProcessRawInput(HWND hwnd, HRAWINPUT rawInputHandle) {
    UINT size = 0;
    if (GetRawInputData(rawInputHandle, RID_INPUT, nullptr, &size,
                        sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1) ||
        size == 0) {
      return;
    }

    std::vector<BYTE> buffer(size);
    if (GetRawInputData(rawInputHandle, RID_INPUT, buffer.data(), &size,
                        sizeof(RAWINPUTHEADER)) != size) {
      return;
    }

    const auto* raw = reinterpret_cast<const RAWINPUT*>(buffer.data());
    if (raw->header.dwType == RIM_TYPEKEYBOARD) {
      ProcessKeyboard(raw->data.keyboard);
    } else if (raw->header.dwType == RIM_TYPEMOUSE) {
      ProcessMouse(hwnd, raw->data.mouse);
    }
  }

  void ProcessKeyboard(const RAWKEYBOARD& keyboard) {
    if (keyboard.VKey == 255) return;

    Keys key = static_cast<Keys>(keyboard.VKey);
    if (keyboard.MakeCode == 42) key = Keys::LeftShift;
    if (keyboard.MakeCode == 54) key = Keys::RightShift;

    if (keyboard.Flags & RI_KEY_BREAK)
      RemovePressedKey(key);
    else
      AddPressedKey(key);
  }

  void ProcessMouse(HWND hwnd, const RAWMOUSE& mouse) {
    const USHORT flags = mouse.usButtonFlags;

    UpdateMouseButton(flags, RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP,
                      Keys::LeftButton);
    UpdateMouseButton(flags, RI_MOUSE_RIGHT_BUTTON_DOWN,
                      RI_MOUSE_RIGHT_BUTTON_UP, Keys::RightButton);
    UpdateMouseButton(flags, RI_MOUSE_MIDDLE_BUTTON_DOWN,
                      RI_MOUSE_MIDDLE_BUTTON_UP, Keys::MiddleButton);
    UpdateMouseButton(flags, RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP,
                      Keys::MouseButtonX1);
    UpdateMouseButton(flags, RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP,
                      Keys::MouseButtonX2);

    MouseOffset = {mouse.lLastX, mouse.lLastY};
    MouseWheelDelta =
        (flags & RI_MOUSE_WHEEL) ? static_cast<SHORT>(mouse.usButtonData) : 0;

    POINT position{};
    if (GetCursorPos(&position) && ScreenToClient(hwnd, &position))
      MousePosition = position;

    const MouseMoveEventArgs args{MousePosition, MouseOffset, MouseWheelDelta};
    const Keys wheelKey = MouseWheelDelta > 0 ? Keys::WheelUp : Keys::WheelDown;
    if (MouseWheelDelta != 0) AddPressedKey(wheelKey);
    MouseMove.Broadcast(args);
    if (MouseWheelDelta != 0) RemovePressedKey(wheelKey);
  }

  void UpdateMouseButton(USHORT flags, USHORT downFlag, USHORT upFlag,
                         Keys key) {
    if (flags & downFlag) AddPressedKey(key);
    if (flags & upFlag) RemovePressedKey(key);
  }

  void UnregisterRawInput() noexcept {
    if (!m_registered) return;

    RAWINPUTDEVICE devices[2]{};
    devices[0].usUsagePage = 0x01;
    devices[0].usUsage = 0x06;
    devices[0].dwFlags = RIDEV_REMOVE;
    devices[1].usUsagePage = 0x01;
    devices[1].usUsage = 0x02;
    devices[1].dwFlags = RIDEV_REMOVE;
    RegisterRawInputDevices(devices, 2, sizeof(RAWINPUTDEVICE));

    m_registered = false;
    m_hwnd = nullptr;
  }

  HWND m_hwnd = nullptr;
  bool m_registered = false;
  std::unordered_set<Keys> m_pressedKeys;
};
