// Update checks against the project's GitHub releases.
// The only network traffic BlockSmith makes: one request to api.github.com (and, when the user
// chooses to install an update, the download of the installer from GitHub).
#pragma once
#include <windows.h>

#include <cstdint>
#include <string>

enum class UpdState { Idle, Checking, UpToDate, Available, Failed, Downloading, Ready, DownloadFailed };

struct UpdInfo {
  std::string version;   // "1.2.0"
  std::string notes;     // release notes (markdown as written on GitHub)
  std::string page;      // release page
  std::string assetUrl;  // installer download
  std::string digest;    // "sha256:..." when GitHub provides it
  int64_t size = 0;
};

void UpdateInit(HWND wakeWindow);
void UpdateCheck();             // starts a check in the background
void UpdateDownload();          // starts downloading the installer of the available version
UpdState UpdateGetState();
UpdInfo UpdateGetInfo();
std::string UpdateGetError();
float UpdateProgress();         // 0..1 while downloading
std::wstring UpdateInstallerPath();  // when Ready
bool VersionNewer(const std::string& a, const std::string& b);  // a > b
