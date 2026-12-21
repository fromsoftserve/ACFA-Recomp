#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <objidl.h>
#include <shellapi.h>

#include <algorithm>
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

#include <string>

#include "launcher_window.h"
#include "updater.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int cmd_show) {
  // Runtime fallback in case the executable is launched without an embedded manifest.
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  std::string updated_to_version;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv != nullptr) {
    const auto helper_exit =
        acfa_launcher::HandleUpdaterCommandLine(argc, argv, &updated_to_version);
    LocalFree(argv);
    if (helper_exit.has_value()) {
      return *helper_exit;
    }
  }

  const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  if (FAILED(com_hr)) {
    MessageBoxW(nullptr, L"Failed to initialize COM.", L"AC:FA Launcher Error",
                MB_OK | MB_ICONERROR);
    return 1;
  }

  ULONG_PTR gdiplus_token = 0;
  Gdiplus::GdiplusStartupInput gdiplus_input;
  if (Gdiplus::GdiplusStartup(&gdiplus_token, &gdiplus_input, nullptr) != Gdiplus::Ok) {
    CoUninitialize();
    MessageBoxW(nullptr, L"Failed to initialize GDI+.", L"AC:FA Launcher Error",
                MB_OK | MB_ICONERROR);
    return 1;
  }

  INITCOMMONCONTROLSEX icc{};
  icc.dwSize = sizeof(icc);
  icc.dwICC = ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
  InitCommonControlsEx(&icc);

  int exit_code = 0;
  {
    acfa_launcher::LauncherWindow window;
    if (!updated_to_version.empty()) {
      window.SetUpdatedToVersion(updated_to_version);
    }
    if (!window.Create(instance)) {
      MessageBoxW(nullptr, L"Failed to create launcher window.", L"AC:FA Launcher Error",
                  MB_OK | MB_ICONERROR);
      exit_code = 1;
    } else {
      window.Show(cmd_show);
      MSG msg{};
      while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window.hwnd(), &msg)) {
          TranslateMessage(&msg);
          DispatchMessageW(&msg);
        }
      }
      exit_code = static_cast<int>(msg.wParam);
    }
  }

  Gdiplus::GdiplusShutdown(gdiplus_token);
  CoUninitialize();
  return exit_code;
}
