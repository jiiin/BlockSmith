// BlockSmith - window, OpenGL context and message loop.
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <dbghelp.h>
#include <cstdio>

#include <algorithm>
#include <string>

#include "app.h"
#include "gl.h"
#include "imgui.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
typedef HGLRC(WINAPI* PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC, HGLRC, const int*);
typedef BOOL(WINAPI* PFNWGLSWAPINTERVALEXTPROC)(int);

static HDC gDC;
static HGLRC gRC;
static bool gRunning = true;
static int gWidth = 1280, gHeight = 800;
static int gBusyFrames = 3;
static bool gInited = false;

static void Frame() {
  static bool inFrame = false;  // file dialogs pump messages from inside a frame
  if (inFrame || !gInited || gWidth <= 0 || gHeight <= 0) return;
  inFrame = true;
  bool anim = AppFrame(gWidth, gHeight);
  SwapBuffers(gDC);
  if (anim) gBusyFrames = 3;
  inFrame = false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
  if (ImGui_ImplWin32_WndProcHandler(h, msg, w, l)) return 1;
  switch (msg) {
    case WM_SIZE:
      gWidth = LOWORD(l), gHeight = HIWORD(l);
      return 0;
    case WM_SIZING:
    case WM_PAINT:
      // keep drawing while the user drags the window border
      if (gInited) Frame();
      ValidateRect(h, nullptr);
      return msg == WM_SIZING ? TRUE : 0;
    case WM_GETMINMAXINFO: {
      auto* mm = (MINMAXINFO*)l;
      mm->ptMinTrackSize = {900, 600};
      return 0;
    }
    case WM_DROPFILES: {
      HDROP drop = (HDROP)w;
      wchar_t path[MAX_PATH * 4];
      UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < n; i++)
        if (DragQueryFileW(drop, i, path, MAX_PATH * 4)) AppDropFile(path);
      DragFinish(drop);
      return 0;
    }
    case WM_APP + 1:  // the updater is taking over: quit without asking
      DestroyWindow(h);
      return 0;
    case WM_CLOSE:
      if (AppConfirmClose()) DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      gRunning = false;
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, w, l);
}

// Writes a readable stack trace to %LOCALAPPDATA%\BlockSmith\crash.log.
static LONG WINAPI CrashHandler(EXCEPTION_POINTERS* ep) {
  wchar_t path[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH);
  if (!n) return EXCEPTION_CONTINUE_SEARCH;
  wcscat_s(path, L"\\BlockSmith");
  CreateDirectoryW(path, nullptr);
  wcscat_s(path, L"\\crash.log");
  FILE* f = _wfopen(path, L"w");
  if (!f) return EXCEPTION_CONTINUE_SEARCH;
  HANDLE proc = GetCurrentProcess(), thread = GetCurrentThread();
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
  SymInitialize(proc, nullptr, TRUE);
  fprintf(f, "Exception 0x%08lX at %p\n", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
  CONTEXT ctx = *ep->ContextRecord;
  STACKFRAME64 sf = {};
  sf.AddrPC.Offset = ctx.Rip, sf.AddrPC.Mode = AddrModeFlat;
  sf.AddrFrame.Offset = ctx.Rbp, sf.AddrFrame.Mode = AddrModeFlat;
  sf.AddrStack.Offset = ctx.Rsp, sf.AddrStack.Mode = AddrModeFlat;
  for (int i = 0; i < 40; i++) {
    if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &sf, &ctx, nullptr, SymFunctionTableAccess64,
                     SymGetModuleBase64, nullptr) || !sf.AddrPC.Offset)
      break;
    char buf[sizeof(SYMBOL_INFO) + 256] = {};
    auto* sym = (SYMBOL_INFO*)buf;
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 d64 = 0;
    DWORD d32 = 0;
    IMAGEHLP_LINE64 line = {sizeof line};
    const char* name = SymFromAddr(proc, sf.AddrPC.Offset, &d64, sym) ? sym->Name : "?";
    if (SymGetLineFromAddr64(proc, sf.AddrPC.Offset, &d32, &line))
      fprintf(f, "  %s  %s:%lu\n", name, line.FileName, line.LineNumber);
    else
      fprintf(f, "  %s\n", name);
  }
  fclose(f);
  return EXCEPTION_CONTINUE_SEARCH;
}

int RunSelfTest(const std::wstring& outDir);  // selftest.cpp

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show) {
  SetUnhandledExceptionFilter(CrashHandler);
  {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 2 && std::wstring(argv[1]) == L"--selftest") return RunSelfTest(argv[2]);
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  WNDCLASSEXW wc = {sizeof wc};
  wc.style = CS_OWNDC;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hIcon = LoadIconW(inst, L"APPICON");
  wc.lpszClassName = L"BlockSmithWnd";
  RegisterClassExW(&wc);

  UINT dpi = GetDpiForSystem();
  float scale = dpi / 96.0f;
  int w = (int)(1400 * scale), h = (int)(880 * scale);
  RECT wa;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  w = std::min(w, (int)(wa.right - wa.left));
  h = std::min(h, (int)(wa.bottom - wa.top));
  HWND hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"BlockSmith 3D", WS_OVERLAPPEDWINDOW,
                              wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - h) / 2,
                              w, h, nullptr, nullptr, inst, nullptr);
  BOOL dark = FALSE;
  DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);

  gDC = GetDC(hwnd);
  PIXELFORMATDESCRIPTOR pfd = {sizeof pfd, 1};
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 32;
  pfd.cDepthBits = 24;
  pfd.cStencilBits = 8;
  SetPixelFormat(gDC, ChoosePixelFormat(gDC, &pfd), &pfd);
  HGLRC legacy = wglCreateContext(gDC);
  wglMakeCurrent(gDC, legacy);
  auto createCtx = (PFNWGLCREATECONTEXTATTRIBSARBPROC)wglGetProcAddress("wglCreateContextAttribsARB");
  if (createCtx) {
    int attrs[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
                   WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0};
    gRC = createCtx(gDC, nullptr, attrs);
  }
  if (gRC) {
    wglMakeCurrent(gDC, gRC);
    wglDeleteContext(legacy);
  } else {
    gRC = legacy;
  }
  if (!LoadGL()) {
    MessageBoxW(hwnd, L"OpenGL 3.3 is required. Please update your graphics driver.", L"BlockSmith", MB_ICONERROR);
    return 1;
  }
  if (auto swap = (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT")) swap(1);

  std::wstring openPath;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv && argc > 1) openPath = argv[1];
  if (argv) LocalFree(argv);

  ShowWindow(hwnd, show == SW_SHOWMINIMIZED ? show : SW_SHOWMAXIMIZED);
  RECT rc;
  GetClientRect(hwnd, &rc);
  gWidth = rc.right, gHeight = rc.bottom;
  AppInit(hwnd, GetDpiForWindow(hwnd) / 96.0f, openPath);
  gInited = true;

  MSG msg;
  while (gRunning) {
    bool had = false;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) gRunning = false;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
      had = true;
    }
    if (!gRunning) break;
    if (had) gBusyFrames = 3;
    if (gBusyFrames > 0) {
      gBusyFrames--;
      Frame();
    } else {
      WaitMessage();  // idle: use no CPU/GPU until something happens
    }
  }
  AppShutdown();
  wglMakeCurrent(nullptr, nullptr);
  wglDeleteContext(gRC);
  ReleaseDC(hwnd, gDC);
  return 0;
}
