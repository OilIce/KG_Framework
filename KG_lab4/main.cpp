#include "Framework.h"
#include "Timer.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
  try {
    Framework framework;
    if (!framework.Initialize(instance, showCommand))
      throw std::runtime_error("Could not initialize the framework.");

    return framework.Run();
  } catch (const std::exception& error) {
    MessageBoxA(nullptr, error.what(), "Application error",
                MB_OK | MB_ICONERROR);
    return 1;
  }
}
