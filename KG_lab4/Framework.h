#pragma once
#include "Renderer.h"
#include "Timer.h"

class Framework {
 public:
  bool Initialize(HINSTANCE instance, int showCommand) {
    if (!m_window.Create(instance, L"40 LET KAK POD NARKOZOM YA PRINIMAL 4 LABY", WindowWidth,
                         WindowHeight)) {
      return false;
    }

    m_renderer.Initialize(m_window.Handle(), WindowWidth, WindowHeight);

    m_timer.Reset();
    m_window.Show(showCommand);
    m_initialized = true;
    return true;
  }

  int Run() {
    if (!m_initialized)
      throw std::runtime_error("Framework has not been initialized.");

    MSG message{};
    bool running = true;

    while (running) {
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
          running = false;
          break;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
      }

      if (!running) break;

      m_timer.Tick();
      Update(m_timer.DeltaTime());

      if (m_window.Input().IsKeyDown(VK_ESCAPE)) {
        m_window.Close();
        continue;
      }

      m_renderer.Render(ClearColor.data(), m_elapsedTime);
    }

    m_renderer.WaitForGpu();
    return static_cast<int>(message.wParam);
  }

 private:
  void Update(double deltaTime) noexcept { m_elapsedTime += deltaTime; }

  inline static constexpr UINT WindowWidth = 960;
  inline static constexpr UINT WindowHeight = 540;
  inline static constexpr std::array<FLOAT, 4> ClearColor = {0.08f, 0.12f,
                                                             0.20f, 1.0f};

  Window m_window;
  D3D12Renderer m_renderer;
  Timer m_timer;
  double m_elapsedTime = 0.0;
  bool m_initialized = false;
};