#pragma once
#include "InputDevice.h"

class Window {
 public:
  bool Create(HINSTANCE instance, const wchar_t* title, int clientWidth,
              int clientHeight) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &Window::StaticWindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = ClassName;

    if (!RegisterClassExW(&windowClass) &&
        GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
      return false;
    }

    const DWORD style = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);

    RECT windowRect{0, 0, clientWidth, clientHeight};
    if (!AdjustWindowRect(&windowRect, style, FALSE)) return false;

    m_hwnd = CreateWindowExW(0, ClassName, title, style, CW_USEDEFAULT,
                             CW_USEDEFAULT, windowRect.right - windowRect.left,
                             windowRect.bottom - windowRect.top, nullptr,
                             nullptr, instance, this);

    if (!m_hwnd) return false;

    if (!m_input.Initialize(m_hwnd)) {
      DestroyWindow(m_hwnd);
      m_hwnd = nullptr;
      return false;
    }

    return true;
  }

  void Show(int showCommand) const {
    ShowWindow(m_hwnd, showCommand);
    UpdateWindow(m_hwnd);
  }

  HWND Handle() const noexcept { return m_hwnd; }

  InputDevice& Input() noexcept { return m_input; }

  void Close() noexcept {
    if (m_hwnd) DestroyWindow(m_hwnd);
  }

 private:
  inline static constexpr wchar_t ClassName[] =
      L"DirectX12FrameworkWindowClass";

  static LRESULT CALLBACK StaticWindowProc(HWND hwnd, UINT message,
                                           WPARAM wParam,
                                           LPARAM lParam) noexcept {
    auto* window =
        reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (message == WM_NCCREATE) {
      const auto* createInfo = reinterpret_cast<const CREATESTRUCTW*>(lParam);

      window = static_cast<Window*>(createInfo->lpCreateParams);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(window));
      window->m_hwnd = hwnd;
    }

    if (window) return window->HandleMessage(hwnd, message, wParam, lParam);

    return DefWindowProcW(hwnd, message, wParam, lParam);
  }

  LRESULT HandleMessage(HWND hwnd, UINT message, WPARAM wParam,
                        LPARAM lParam) noexcept {
    m_input.ProcessMessage(hwnd, message, wParam, lParam);

    switch (message) {
      case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

      case WM_ERASEBKGND:
        return 1;

      case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        m_hwnd = nullptr;
        return DefWindowProcW(hwnd, message, wParam, lParam);

      default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
  }

  HWND m_hwnd = nullptr;
  InputDevice m_input;
};
