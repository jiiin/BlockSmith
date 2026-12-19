// BlockSmith 3D setup.
//
// Installs for the current Windows user only, so it never needs administrator rights:
//   %LOCALAPPDATA%\Programs\BlockSmith 3D\  BlockSmith.exe, Uninstall.exe, LICENSE.txt, THIRD_PARTY_NOTICES.txt
// plus a Start menu shortcut, an optional desktop shortcut, the .bsm file type, and an entry in
// Settings > Apps so it can be removed like any other program.
//
// Command line:
//   (nothing)               install, asking the usual questions
//   /silent                 install without questions (keeps the existing desktop-shortcut choice)
//   /update <pid>           used by the app's updater: wait for that process to exit, install, start BlockSmith
//   /uninstall [/quiet]     remove BlockSmith (Settings > Apps runs this)
//   /uninstall-now <dir> [/quiet]   internal: the copy in %TEMP% that does the removing
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <string>
#include <vector>

#include "../version.h"

#define WIDEN2(x) L##x
#define WIDEN(x) WIDEN2(x)
static const wchar_t* kAppName = L"BlockSmith 3D";
static const wchar_t* kVersion = WIDEN(BS_VERSION);
static const wchar_t* kUninstKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\BlockSmith3D";
static const wchar_t* kProgId = L"BlockSmith.Design";

static std::wstring KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  std::wstring r;
  if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p))) r = p;
  CoTaskMemFree(p);
  return r;
}
static std::wstring InstallDir() { return KnownFolder(FOLDERID_UserProgramFiles) + L"\\BlockSmith 3D"; }
static std::wstring StartMenuLink() { return KnownFolder(FOLDERID_Programs) + L"\\BlockSmith 3D.lnk"; }
static std::wstring DesktopLink() { return KnownFolder(FOLDERID_Desktop) + L"\\BlockSmith 3D.lnk"; }
static std::wstring SelfPath() {
  wchar_t b[MAX_PATH * 2];
  GetModuleFileNameW(nullptr, b, MAX_PATH * 2);
  return b;
}
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// ---------------------------------------------------------------- dialogs
static int Ask(const wchar_t* title, const wchar_t* text, const TASKDIALOG_BUTTON* buttons, int nButtons,
               int defButton, const wchar_t* checkText = nullptr, BOOL* checked = nullptr,
               PCWSTR icon = nullptr) {
  TASKDIALOGCONFIG c = {sizeof c};
  c.hInstance = GetModuleHandleW(nullptr);
  c.pszWindowTitle = L"BlockSmith 3D Setup";
  c.pszMainIcon = icon ? icon : L"APPICON";
  c.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT | (icon ? 0 : TDF_USE_HICON_MAIN);
  HICON big = nullptr;
  if (!icon) {
    LoadIconWithScaleDown(c.hInstance, L"APPICON", GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), &big);
    c.hMainIcon = big;
  }
  c.pszMainInstruction = title;
  c.pszContent = text;
  c.pButtons = buttons;
  c.cButtons = nButtons;
  c.nDefaultButton = defButton;
  if (checkText) {
    c.pszVerificationText = checkText;
    if (checked && *checked) c.dwFlags |= TDF_VERIFICATION_FLAG_CHECKED;
  }
  int pressed = 0;
  TaskDialogIndirect(&c, &pressed, nullptr, checked);
  if (big) DestroyIcon(big);
  return pressed;
}
static void Error(const std::wstring& text) {
  TASKDIALOG_BUTTON ok[] = {{IDOK, L"OK"}};
  Ask(L"Something went wrong", text.c_str(), ok, 1, IDOK, nullptr, nullptr, TD_ERROR_ICON);
}

// ---------------------------------------------------------------- files
static bool WriteResource(const wchar_t* name, const std::wstring& path) {
  HRSRC r = FindResourceW(nullptr, name, RT_RCDATA);
  if (!r) return false;
  HGLOBAL g = LoadResource(nullptr, r);
  const void* data = LockResource(g);
  DWORD size = SizeofResource(nullptr, r);
  std::wstring tmp = path + L".new";
  HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD w = 0;
  bool ok = WriteFile(f, data, size, &w, nullptr) && w == size;
  CloseHandle(f);
  if (ok) ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
  if (!ok) DeleteFileW(tmp.c_str());
  return ok;
}

// True if the installed BlockSmith.exe is in use (BlockSmith is open).
static bool AppInUse(const std::wstring& exe) {
  if (!Exists(exe)) return false;
  HANDLE f = CreateFileW(exe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
  CloseHandle(f);
  return false;
}

static bool MakeShortcut(const std::wstring& link, const std::wstring& target, const std::wstring& dir) {
  IShellLinkW* sl = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return false;
  sl->SetPath(target.c_str());
  sl->SetWorkingDirectory(dir.c_str());
  sl->SetIconLocation(target.c_str(), 0);
  sl->SetDescription(L"Simple 3D design for 3D printing");
  IPersistFile* pf = nullptr;
  bool ok = SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && SUCCEEDED(pf->Save(link.c_str(), TRUE));
  if (pf) pf->Release();
  sl->Release();
  return ok;
}

static void SetStr(HKEY k, const wchar_t* name, const std::wstring& v) {
  RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
static void SetDword(HKEY k, const wchar_t* name, DWORD v) { RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, 4); }
static void SetKeyDefault(const std::wstring& path, const std::wstring& v) {
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
    SetStr(k, nullptr, v);
    RegCloseKey(k);
  }
}
static std::wstring GetStr(HKEY root, const std::wstring& path, const wchar_t* name) {
  wchar_t b[1024];
  DWORD n = sizeof b;
  if (RegGetValueW(root, path.c_str(), name, RRF_RT_REG_SZ, nullptr, b, &n) != ERROR_SUCCESS) return L"";
  return b;
}

static void Register(const std::wstring& dir) {
  std::wstring exe = dir + L"\\BlockSmith.exe", un = dir + L"\\Uninstall.exe";
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
    SetStr(k, L"DisplayName", kAppName);
    SetStr(k, L"DisplayVersion", kVersion);
    SetStr(k, L"Publisher", L"BlockSmith 3D");
    SetStr(k, L"DisplayIcon", exe + L",0");
    SetStr(k, L"InstallLocation", dir);
    SetStr(k, L"UninstallString", L"\"" + un + L"\" /uninstall");
    SetStr(k, L"QuietUninstallString", L"\"" + un + L"\" /uninstall /quiet");
    SetStr(k, L"URLInfoAbout", WIDEN(BS_WEBSITE));
    SetStr(k, L"HelpLink", WIDEN(BS_ISSUES));
    SetDword(k, L"NoModify", 1);
    SetDword(k, L"NoRepair", 1);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fa)) SetDword(k, L"EstimatedSize", fa.nFileSizeLow / 1024 + 4096);
    RegCloseKey(k);
  }
  // .bsm files open in BlockSmith
  std::wstring cls = std::wstring(L"Software\\Classes\\") + kProgId;
  SetKeyDefault(L"Software\\Classes\\.bsm", kProgId);
  SetKeyDefault(cls, L"BlockSmith design");
  SetKeyDefault(cls + L"\\DefaultIcon", exe + L",0");
  SetKeyDefault(cls + L"\\shell\\open\\command", L"\"" + exe + L"\" \"%1\"");
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

// Copies the files in. `desktop`: -1 = leave the desktop shortcut as it is, 0 = remove, 1 = add.
static bool InstallFiles(const std::wstring& dir, int desktop, std::wstring& err) {
  SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  std::wstring exe = dir + L"\\BlockSmith.exe";
  if (!WriteResource(L"PAYLOAD_APP", exe)) {
    err = L"Could not write " + exe + L".";
    return false;
  }
  WriteResource(L"PAYLOAD_LICENSE", dir + L"\\LICENSE.txt");
  WriteResource(L"PAYLOAD_NOTICES", dir + L"\\THIRD_PARTY_NOTICES.txt");
  std::wstring self = SelfPath(), un = dir + L"\\Uninstall.exe";
  if (_wcsicmp(self.c_str(), un.c_str()) != 0) CopyFileW(self.c_str(), un.c_str(), FALSE);
  MakeShortcut(StartMenuLink(), exe, dir);
  if (desktop == 1) MakeShortcut(DesktopLink(), exe, dir);
  if (desktop == 0) DeleteFileW(DesktopLink().c_str());
  Register(dir);
  return true;
}

static void Launch(const std::wstring& exe) {
  ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------- update-check choice
// Saved where the app keeps its preferences: %LOCALAPPDATA%\BlockSmith\prefs.json
static void SaveUpdateChoice(bool on) {
  std::wstring dir = KnownFolder(FOLDERID_LocalAppData) + L"\\BlockSmith";
  CreateDirectoryW(dir.c_str(), nullptr);
  std::wstring path = dir + L"\\prefs.json";
  std::string text, val = on ? "true" : "false";
  if (HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
      f != INVALID_HANDLE_VALUE) {
    DWORD n = GetFileSize(f, nullptr), got = 0;
    if (n != INVALID_FILE_SIZE && n < 65536) {
      text.resize(n);
      if (!ReadFile(f, &text[0], n, &got, nullptr)) text.clear();
      text.resize(got);
    }
    CloseHandle(f);
  }
  size_t k = text.find("\"checkUpdates\":");
  if (k != std::string::npos) {
    size_t v = k + 15, e = text.find_first_of(",}", v);
    text = text.substr(0, v) + val + (e == std::string::npos ? "}" : text.substr(e));
  } else if (text.find('{') != std::string::npos && text.find('}') != std::string::npos) {
    size_t b = text.find('{') + 1;
    bool empty = text.find_first_not_of(" \r\n\t", b) == text.find('}', b);
    text.insert(b, "\"checkUpdates\":" + val + (empty ? "" : ","));
  } else {
    text = "{\"checkUpdates\":" + val + "}";
  }
  std::wstring tmp = path + L".tmp";
  HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  DWORD w = 0;
  WriteFile(f, text.data(), (DWORD)text.size(), &w, nullptr);
  CloseHandle(f);
  MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

static HRESULT CALLBACK LinkCallback(HWND, UINT msg, WPARAM, LPARAM l, LONG_PTR) {
  if (msg == TDN_HYPERLINK_CLICKED) ShellExecuteW(nullptr, L"open", (LPCWSTR)l, nullptr, nullptr, SW_SHOWNORMAL);
  return S_OK;
}

// ---------------------------------------------------------------- install
static int Install(bool silent) {
  std::wstring dir = InstallDir(), exe = dir + L"\\BlockSmith.exe";
  std::wstring have = GetStr(HKEY_CURRENT_USER, kUninstKey, L"DisplayVersion");
  BOOL desktop = have.empty() ? TRUE : Exists(DesktopLink());
  int updates = -1;  // -1 = leave the user's earlier choice alone
  if (!silent) {
    std::wstring title = have.empty() ? std::wstring(L"Install BlockSmith 3D ") + kVersion
                         : have == kVersion ? std::wstring(L"Reinstall BlockSmith 3D ") + kVersion
                                            : L"Update BlockSmith 3D " + have + L" to " + kVersion;
    std::wstring text = L"Simple, fast 3D design for 3D printing. Free and open source (GPL-3.0).\n\n"
                        L"It installs for your Windows account only; no administrator rights are needed.\n"
                        L"Folder: " + dir;
    TASKDIALOG_BUTTON b[] = {{IDOK, have.empty() ? L"Install" : have == kVersion ? L"Reinstall" : L"Update"},
                             {IDCANCEL, L"Cancel"}};
    TASKDIALOG_BUTTON radios[] = {{101, L"Check for updates automatically"}, {102, L"Don't check for updates"}};
    TASKDIALOGCONFIG c = {sizeof c};
    c.hInstance = GetModuleHandleW(nullptr);
    c.pszWindowTitle = L"BlockSmith 3D Setup";
    c.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_USE_HICON_MAIN | TDF_ENABLE_HYPERLINKS |
                (desktop ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    HICON big = nullptr;
    LoadIconWithScaleDown(c.hInstance, L"APPICON", GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), &big);
    c.hMainIcon = big;
    c.pszMainInstruction = title.c_str();
    c.pszContent = text.c_str();
    c.pButtons = b;
    c.cButtons = 2;
    c.nDefaultButton = IDOK;
    c.pRadioButtons = radios;
    c.cRadioButtons = 2;
    c.nDefaultRadioButton = 101;
    c.pszVerificationText = L"Put a shortcut on the desktop";
    c.pszFooterIcon = TD_INFORMATION_ICON;
    c.pszFooter = L"Update checks only ask GitHub whether a newer version is out; nothing about you or your designs "
                  L"is sent. You can change this later under Help. "
                  L"<a href=\"" WIDEN(BS_WEBSITE) L"privacy.html\">Privacy policy</a>";
    c.pfCallback = LinkCallback;
    int pressed = 0, radio = 101;
    TaskDialogIndirect(&c, &pressed, &radio, &desktop);
    if (big) DestroyIcon(big);
    if (pressed != IDOK) return 1;
    updates = radio == 101 ? 1 : 0;
  }
  while (AppInUse(exe)) {
    if (silent) return 2;
    TASKDIALOG_BUTTON b[] = {{IDRETRY, L"Try again"}, {IDCANCEL, L"Cancel"}};
    if (Ask(L"Please close BlockSmith first", L"BlockSmith is open. Save your work and close it, then press Try again.",
            b, 2, IDRETRY) != IDRETRY)
      return 1;
  }
  std::wstring err;
  if (!InstallFiles(dir, desktop ? 1 : 0, err)) {
    if (!silent) Error(err);
    return 3;
  }
  if (updates >= 0) SaveUpdateChoice(updates == 1);
  if (!silent) {
    TASKDIALOG_BUTTON b[] = {{IDOK, L"Open BlockSmith"}, {IDCANCEL, L"Close"}};
    std::wstring text = L"You'll find it in the Start menu. To remove it later, use Settings > Apps.\n\n"
                        L"BlockSmith is free. If you enjoy it, you can support it from Help > Donate.";
    if (Ask(L"BlockSmith 3D is installed", text.c_str(), b, 2, IDOK) == IDOK) Launch(exe);
  }
  return 0;
}

// Started by the app's updater after it has downloaded this file.
static int Update(DWORD pid) {
  if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
    WaitForSingleObject(p, 60000);
    CloseHandle(p);
  }
  std::wstring dir = InstallDir(), exe = dir + L"\\BlockSmith.exe", err;
  for (int i = 0; i < 40 && AppInUse(exe); i++) Sleep(250);
  if (AppInUse(exe)) {
    Error(L"BlockSmith is still open, so it could not be updated. Close it and run the update again from Help > Check for updates.");
    return 2;
  }
  if (!InstallFiles(dir, -1, err)) {
    Error(L"The update could not be installed.\n\n" + err);
    return 3;
  }
  Launch(exe);
  return 0;
}

// ---------------------------------------------------------------- uninstall
static void RemoveFiles(const std::wstring& dir) {
  for (const wchar_t* f : {L"BlockSmith.exe", L"Uninstall.exe", L"LICENSE.txt", L"THIRD_PARTY_NOTICES.txt"})
    DeleteFileW((dir + L"\\" + f).c_str());
  RemoveDirectoryW(dir.c_str());  // only if empty: never deletes anything the user put there
  DeleteFileW(StartMenuLink().c_str());
  DeleteFileW(DesktopLink().c_str());
  RegDeleteTreeW(HKEY_CURRENT_USER, kUninstKey);
  if (GetStr(HKEY_CURRENT_USER, L"Software\\Classes\\.bsm", nullptr) == kProgId)
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\.bsm");
  RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\") + kProgId).c_str());
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

static int UninstallNow(const std::wstring& dir, bool quiet) {
  if (!quiet) {
    TASKDIALOG_BUTTON b[] = {{IDOK, L"Remove"}, {IDCANCEL, L"Cancel"}};
    if (Ask(L"Remove BlockSmith 3D?",
            L"The program and its shortcuts will be removed.\n\nYour designs, shape library and settings are kept, "
            L"in case you install it again.",
            b, 2, IDCANCEL) != IDOK)
      return 1;
  }
  while (AppInUse(dir + L"\\BlockSmith.exe")) {
    if (quiet) return 2;
    TASKDIALOG_BUTTON b[] = {{IDRETRY, L"Try again"}, {IDCANCEL, L"Cancel"}};
    if (Ask(L"Please close BlockSmith first", L"BlockSmith is open. Save your work and close it, then press Try again.",
            b, 2, IDRETRY) != IDRETRY)
      return 1;
  }
  // Uninstall.exe was running a moment ago; give it time to exit
  for (int i = 0; i < 20 && Exists(dir + L"\\Uninstall.exe") && !DeleteFileW((dir + L"\\Uninstall.exe").c_str()); i++)
    Sleep(150);
  RemoveFiles(dir);
  if (!quiet) {
    TASKDIALOG_BUTTON b[] = {{IDOK, L"OK"}};
    Ask(L"BlockSmith 3D was removed", L"Thanks for trying it.", b, 1, IDOK);
  }
  return 0;
}

// Run from the install folder: copy ourselves to %TEMP% so the folder can be deleted, and run that copy.
static int Uninstall(bool quiet) {
  std::wstring dir = SelfPath();
  dir = dir.substr(0, dir.find_last_of(L"\\/"));
  if (!Exists(dir + L"\\BlockSmith.exe")) dir = InstallDir();
  wchar_t tmp[MAX_PATH];
  GetTempPathW(MAX_PATH, tmp);
  std::wstring copy = std::wstring(tmp) + L"BlockSmith-uninstall.exe";
  if (!CopyFileW(SelfPath().c_str(), copy.c_str(), FALSE)) return UninstallNow(dir, quiet);
  std::wstring args = L"/uninstall-now \"" + dir + L"\"" + (quiet ? L" /quiet" : L"");
  SHELLEXECUTEINFOW si = {sizeof si};
  si.fMask = quiet ? SEE_MASK_NOCLOSEPROCESS : 0;
  si.lpFile = copy.c_str();
  si.lpParameters = args.c_str();
  si.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&si)) return UninstallNow(dir, quiet);
  if (si.hProcess) {  // quiet: callers expect us to finish the job before we return
    WaitForSingleObject(si.hProcess, 60000);
    CloseHandle(si.hProcess);
  }
  return 0;
}

// The temp copy deletes itself a few seconds after it exits, along with Uninstall.exe if that was
// still running, and the install folder if it is then empty.
static void DeleteSelfLater(const std::wstring& dir) {
  std::wstring cmd = L"cmd.exe /c ping 127.0.0.1 -n 4 > nul & del /q \"" + SelfPath() + L"\"";
  if (!Exists(dir + L"\\BlockSmith.exe"))
    cmd += L" & del /q \"" + dir + L"\\Uninstall.exe\" & rmdir \"" + dir + L"\"";
  STARTUPINFOW si = {sizeof si};
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi;
  if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::vector<std::wstring> a(argv + 1, argv + argc);
  LocalFree(argv);
  auto has = [&](const wchar_t* f) {
    for (auto& s : a)
      if (_wcsicmp(s.c_str(), f) == 0) return true;
    return false;
  };
  int rc;
  if (a.size() >= 2 && _wcsicmp(a[0].c_str(), L"/update") == 0) rc = Update((DWORD)_wtoi(a[1].c_str()));
  else if (a.size() >= 2 && _wcsicmp(a[0].c_str(), L"/uninstall-now") == 0) {
    rc = UninstallNow(a[1], has(L"/quiet"));
    DeleteSelfLater(a[1]);
  } else if (has(L"/uninstall")) rc = Uninstall(has(L"/quiet"));
  else rc = Install(has(L"/silent"));
  CoUninitialize();
  return rc;
}
