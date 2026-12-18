#pragma once

#include "includes.h"
class InputDevice {
 public:
  void ProcessMessage(UINT message, WPARAM wParam) noexcept {
    if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
      if (wParam < m_keys.size()) m_keys[wParam] = true;
    } else if (message == WM_KEYUP || message == WM_SYSKEYUP) {
      if (wParam < m_keys.size()) m_keys[wParam] = false;
    } else if (message == WM_KILLFOCUS) {
      m_keys.fill(false);
    }
  }

  bool IsKeyDown(int virtualKey) const noexcept {
    return virtualKey >= 0 && virtualKey < static_cast<int>(m_keys.size()) &&
           m_keys[virtualKey];
  }

 private:
  std::array<bool, 256> m_keys{};
};