// Update checks against GitHub releases (see update.h).
#include "update.h"

#include <bcrypt.h>
#include <winhttp.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#include "json.h"
#include "version.h"

static HWND gWake;
static std::mutex gMu;
static std::atomic<UpdState> gState{UpdState::Idle};
static std::atomic<float> gProgress{0};
static UpdInfo gInfo;
static std::string gError;
static std::wstring gInstaller;

static void Wake() {
  if (gWake) PostMessageW(gWake, WM_NULL, 0, 0);
}
static void SetState(UpdState s, const std::string& err = "") {
  {
    std::lock_guard<std::mutex> l(gMu);
    if (!err.empty()) gError = err;
  }
  gState = s;
  Wake();
}

static std::wstring Widen(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
  return w;
}

// GET over HTTPS. Writes the body to `out` (or to the file `file` if given). Follows redirects.
static bool HttpGet(const std::string& url, std::string* out, const std::wstring* file, int64_t expect,
                    std::string& err) {
  std::wstring wurl = Widen(url);
  URL_COMPONENTS uc = {sizeof uc};
  wchar_t host[256], path[2048];
  uc.lpszHostName = host, uc.dwHostNameLength = 256;
  uc.lpszUrlPath = path, uc.dwUrlPathLength = 2048;
  wchar_t extra[2048];
  uc.lpszExtraInfo = extra, uc.dwExtraInfoLength = 2048;
  if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
    err = "bad address";
    return false;
  }
  std::wstring fullPath = std::wstring(path) + extra;
  HINTERNET ses = WinHttpOpen(L"BlockSmith-Updater/" BS_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) ses = WinHttpOpen(L"BlockSmith-Updater", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) {
    err = "network unavailable";
    return false;
  }
  WinHttpSetTimeouts(ses, 10000, 10000, 15000, 30000);
  HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
  HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                      : nullptr;
  bool ok = false;
  HANDLE fh = INVALID_HANDLE_VALUE;
  if (req) {
    const wchar_t* hdr = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    if (WinHttpSendRequest(req, hdr, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
      DWORD status = 0, sz = sizeof status;
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                          &status, &sz, WINHTTP_NO_HEADER_INDEX);
      if (status == 404) err = "no release published yet";
      else if (status == 403 || status == 429) err = "GitHub is busy, try again later";
      else if (status != 200) err = "server answered " + std::to_string(status);
      else {
        if (file) fh = CreateFileW(file->c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file && fh == INVALID_HANDLE_VALUE) err = "could not write the download";
        else {
          int64_t got = 0;
          std::vector<char> buf(1 << 16);
          ok = true;
          for (;;) {
            DWORD n = 0;
            if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &n)) {
              ok = false, err = "connection lost";
              break;
            }
            if (n == 0) break;
            got += n;
            if (out) out->append(buf.data(), n);
            if (file) {
              DWORD w = 0;
              if (!WriteFile(fh, buf.data(), n, &w, nullptr) || w != n) {
                ok = false, err = "could not write the download";
                break;
              }
            }
            if (expect > 0) gProgress = (float)got / (float)expect, Wake();
            if (out && out->size() > (8 << 20)) {
              ok = false, err = "answer too large";
              break;
            }
          }
          if (ok && expect > 0 && got != expect) ok = false, err = "download incomplete";
        }
      }
    } else {
      err = "could not reach GitHub (offline?)";
    }
  } else {
    err = "could not reach GitHub";
  }
  if (fh != INVALID_HANDLE_VALUE) CloseHandle(fh);
  if (req) WinHttpCloseHandle(req);
  if (con) WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  return ok;
}

static bool Sha256File(const std::wstring& path, std::string& hex) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
            BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0;
  std::vector<unsigned char> buf(1 << 16);
  DWORD n = 0;
  while (ok && ReadFile(f, buf.data(), (DWORD)buf.size(), &n, nullptr) && n > 0) ok = BCryptHashData(h, buf.data(), n, 0) == 0;
  unsigned char d[32];
  if (ok) ok = BCryptFinishHash(h, d, 32, 0) == 0;
  if (h) BCryptDestroyHash(h);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  CloseHandle(f);
  if (!ok) return false;
  char b[65];
  for (int i = 0; i < 32; i++) snprintf(b + i * 2, 3, "%02x", d[i]);
  hex = b;
  return true;
}

static void ParseVersion(const std::string& v, int out[3]) {
  out[0] = out[1] = out[2] = 0;
  const char* p = v.c_str();
  while (*p && (*p < '0' || *p > '9')) p++;  // skip a leading "v"
  sscanf(p, "%d.%d.%d", &out[0], &out[1], &out[2]);
}
bool VersionNewer(const std::string& a, const std::string& b) {
  int x[3], y[3];
  ParseVersion(a, x), ParseVersion(b, y);
  for (int i = 0; i < 3; i++)
    if (x[i] != y[i]) return x[i] > y[i];
  return false;
}

static void CheckThread() {
  std::string body, err;
  if (!HttpGet("https://api.github.com/repos/" BS_REPO "/releases/latest", &body, nullptr, 0, err)) {
    SetState(UpdState::Failed, err);
    return;
  }
  Json j;
  if (!Json::parse(body, j) || j.type != Json::Obj) {
    SetState(UpdState::Failed, "unexpected answer from GitHub");
    return;
  }
  UpdInfo info;
  info.version = j.str("tag_name", "");
  if (!info.version.empty() && (info.version[0] == 'v' || info.version[0] == 'V')) info.version.erase(0, 1);
  info.notes = j.str("body", "");
  info.page = j.str("html_url", BS_GITHUB "/releases");
  for (auto& a : j["assets"].a) {
    std::string name = a.str("name", "");
    if (name.size() > 4 && name.find("Setup") != std::string::npos && name.substr(name.size() - 4) == ".exe") {
      info.assetUrl = a.str("browser_download_url", "");
      info.size = (int64_t)a.num("size", 0);
      info.digest = a.str("digest", "");
    }
  }
  {
    std::lock_guard<std::mutex> l(gMu);
    gInfo = info;
  }
  bool newer = VersionNewer(info.version, BS_VERSION) && !info.assetUrl.empty();
  SetState(newer ? UpdState::Available : UpdState::UpToDate);
}

static void DownloadThread(UpdInfo info) {
  wchar_t tmp[MAX_PATH];
  GetTempPathW(MAX_PATH, tmp);
  std::wstring path = std::wstring(tmp) + L"BlockSmith-Setup-" + Widen(info.version) + L".exe";
  std::string err;
  gProgress = 0;
  if (!HttpGet(info.assetUrl, nullptr, &path, info.size, err)) {
    DeleteFileW(path.c_str());
    SetState(UpdState::DownloadFailed, err);
    return;
  }
  if (info.digest.rfind("sha256:", 0) == 0) {
    std::string hex;
    if (!Sha256File(path, hex) || hex != info.digest.substr(7)) {
      DeleteFileW(path.c_str());
      SetState(UpdState::DownloadFailed, "the download was damaged (checksum mismatch)");
      return;
    }
  }
  {
    std::lock_guard<std::mutex> l(gMu);
    gInstaller = path;
  }
  SetState(UpdState::Ready);
}

void UpdateInit(HWND w) { gWake = w; }
void UpdateCheck() {
  UpdState s = gState;
  if (s == UpdState::Checking || s == UpdState::Downloading) return;
  gState = UpdState::Checking;
  std::thread(CheckThread).detach();
}
void UpdateDownload() {
  if (gState != UpdState::Available && gState != UpdState::DownloadFailed) return;
  gState = UpdState::Downloading;
  std::thread(DownloadThread, UpdateGetInfo()).detach();
}
UpdState UpdateGetState() { return gState; }
UpdInfo UpdateGetInfo() {
  std::lock_guard<std::mutex> l(gMu);
  return gInfo;
}
std::string UpdateGetError() {
  std::lock_guard<std::mutex> l(gMu);
  return gError;
}
float UpdateProgress() { return gProgress; }
std::wstring UpdateInstallerPath() {
  std::lock_guard<std::mutex> l(gMu);
  return gInstaller;
}
