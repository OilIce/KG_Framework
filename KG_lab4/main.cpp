#include "Framework.h"
#include "Timer.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
  Framework framework;
  framework.Initialize(instance, showCommand);
  return framework.Run();
}
