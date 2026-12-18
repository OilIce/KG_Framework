#pragma once
#include "includes.h"
class Timer {
 public:
  Timer() {
    if (!QueryPerformanceFrequency(&m_frequency))
      throw std::runtime_error("QueryPerformanceFrequency failed.");

    Reset();
  }

  void Reset() {
    if (!QueryPerformanceCounter(&m_startTime))
      throw std::runtime_error("QueryPerformanceCounter failed.");

    m_previousTime = m_startTime;
    m_deltaTime = 0.0;
  }

  void Tick() {
    LARGE_INTEGER currentTime{};
    if (!QueryPerformanceCounter(&currentTime))
      throw std::runtime_error("QueryPerformanceCounter failed.");

    const LONGLONG elapsedTicks =
        currentTime.QuadPart - m_previousTime.QuadPart;

    m_deltaTime = static_cast<double>(elapsedTicks) /
                  static_cast<double>(m_frequency.QuadPart);

    if (m_deltaTime < 0.0) m_deltaTime = 0.0;

    m_previousTime = currentTime;
  }

  double DeltaTime() const noexcept { return m_deltaTime; }

  double TotalTime() const {
    LARGE_INTEGER currentTime{};
    if (!QueryPerformanceCounter(&currentTime))
      throw std::runtime_error("QueryPerformanceCounter failed.");

    const LONGLONG elapsedTicks = currentTime.QuadPart - m_startTime.QuadPart;

    return static_cast<double>(elapsedTicks) /
           static_cast<double>(m_frequency.QuadPart);
  }

 private:
  LARGE_INTEGER m_frequency{};
  LARGE_INTEGER m_startTime{};
  LARGE_INTEGER m_previousTime{};
  double m_deltaTime = 0.0;
};