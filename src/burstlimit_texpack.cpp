// "Download HD Texture Pack": fetches a texture pack from texture_pack_url, checks it, extracts it
// into textures\replace and makes its fast-loading copy (texture_pack_cache.h).
//
// texture_pack_url is an archive link (.zip / .rar / .7z, or a Google Drive share link - then
// texture_pack_size / texture_pack_sha256 / texture_pack_credit describe it) or a small TOML
// catalog:
//
//   [pack]
//   name = "HD Texture Pack"
//   format = "zip"                 # zip | rar | 7z - what Windows' own tar.exe reads
//   size = 7899496105              # bytes of the whole archive (all parts joined)
//   extracted_size = 7945652836    # bytes of the extracted files (free-space check)
//   files = 3033                   # optional: number of files (extraction progress)
//   sha256 = "..."                 # optional: of the whole archive (checked before extracting)
//   credit = "..."                 # optional: the author, shown with the download row
//   url = "https://..."            # one file, or:
//   repo = "owner/name"            # parts as GitHub release asset ids:
//   parts = [123, 124]             #   https://api.github.com/repos/<repo>/releases/assets/<id>
//                                  # (or parts = ["https://...", ...]); joined in this order
//
// Downloads go through WinHTTP (TLS 1.2 / 1.3; proxy: automatic, then the system default, then
// none; redirects followed; a part already partly there is resumed with a Range request), with
// the system curl.exe as the fallback. Google Drive: share links become the direct download
// (drive.usercontent.google.com, confirm=t); its "can't scan for viruses" page is followed, its
// quota / rate-limit pages become a clear error (the start screen then offers the link in the
// browser). Extraction: libarchive built into the game (BURSTLIMIT_HAVE_LIBARCHIVE: RAR5 / RAR /
// zip / 7z on every Windows and under Wine / Proton), then the system tar.exe (Windows 10 1803+;
// Windows 10's libarchive 3.3 has no RAR5). Absolute paths and ".." are never written.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <cstring>
#include <cctype>

#include <windows.h>
#include <shellapi.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/graphics/texture_pack_cache.h>
#include <rex/logging.h>

#if defined(BURSTLIMIT_HAVE_LIBARCHIVE)
#include <archive.h>
#include <archive_entry.h>
#endif

#include "burstlimit_texpack.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "shell32.lib")

// The HD Texture Pack: Google Drive, "Dragon Ball Burst Limit HD Texture Pack.rar" (RAR5,
// 3033 PNGs in replace/, 7.4 GB extracted).
#define BURSTLIMIT_PACK_URL \
  "https://drive.google.com/file/d/1FR6IdH0znHphWpHQhGE3iIVcRmHly96b/view?usp=sharing"
#define BURSTLIMIT_PACK_SIZE 7899496105ll
#define BURSTLIMIT_PACK_SHA256 "c20dc613ad071bd51993df27aaf0f09d6c5349b69b8e04002698c8101bfcf0bd"

REXCVAR_DEFINE_STRING(texture_pack_url, BURSTLIMIT_PACK_URL, "GPU/Texture Replacement",
                      "Where Download HD Texture Pack gets the pack: an archive link (.zip / .rar / "
                      ".7z or a Google Drive share link) or a pack catalog (.toml, see "
                      "burstlimit_texpack.cpp). Empty = no download offered");
REXCVAR_DEFINE_INT64(texture_pack_size, BURSTLIMIT_PACK_SIZE, "GPU/Texture Replacement",
                     "Bytes of the texture_pack_url archive (0 = not checked; a .toml catalog "
                     "has its own)");
REXCVAR_DEFINE_STRING(texture_pack_sha256, BURSTLIMIT_PACK_SHA256, "GPU/Texture Replacement",
                      "SHA-256 of the texture_pack_url archive (empty = not checked)");
REXCVAR_DEFINE_STRING(texture_pack_credit, "Prince Vegeta (@SSGPrinceVegeta)", "GPU/Texture Replacement",
                      "Credit shown for the texture_pack_url pack");
REXCVAR_DEFINE_STRING(texture_pack_credit_link, "https://linktr.ee/ssgprincevegeta",
                      "GPU/Texture Replacement",
                      "The pack author's page, shown with texture_pack_credit and opened by the "
                      "start screen's / settings menu's author link (empty = none)");

namespace {

namespace fs = std::filesystem;
namespace texture_pack = rex::graphics::texture_pack;

struct PackInfo {
  std::string name = "HD Texture Pack";
  std::string format;
  uint64_t size = 0;
  uint64_t extracted_size = 0;
  uint32_t files = 0;
  std::string sha256;
  std::string credit;
  std::vector<std::string> parts;  // URLs, joined in this order
};

}  // namespace


namespace {

struct Job {
  std::mutex mutex;
  BurstLimitTexPackStatus::State state = BurstLimitTexPackStatus::State::kOff;
  std::string error;
  std::string credit;
  std::string name = "HD Texture Pack";
  std::atomic<uint64_t> done{0};
  std::atomic<uint64_t> total{0};
  std::atomic<bool> running{false};
  std::atomic<bool> stop{false};
};

Job& GetJob() {
  // Never destroyed: the worker may still run while the process exits.
  static Job* job = new Job();
  return *job;
}

std::wstring Widen(const std::string& text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
  std::wstring wide(size_t(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), length);
  return wide;
}

std::string Lower(std::string text) {
  for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

fs::path TexturesFolder() {
  // (texture_folder is the renderer plugin's cvar: read by name.)
  const std::string configured = rex::cvar::GetFlagByName("texture_folder");
  if (!configured.empty()) return rex::to_path(configured);
  return rex::filesystem::GetExecutableFolder() / "textures";
}

bool PackInstalled(const fs::path& textures) {
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(textures / "replace", ec)) {
    const std::string ext = Lower(entry.path().extension().string());
    if (ext == ".png" || ext == ".dds") return true;
  }
  return false;
}

std::string FormatFromName(const std::string& url) {
  std::string path = Lower(url.substr(0, url.find_first_of("?#")));
  for (const char* ext : {".zip", ".rar", ".7z", ".toml"}) {
    const size_t n = std::strlen(ext);
    if (path.size() >= n && path.compare(path.size() - n, n, ext) == 0) return ext + 1;
  }
  return {};
}

// A download link from texture_pack_url or the catalog: http(s) only, no spaces, quotes or control
// characters (it goes into curl.exe's command line in the fallback, and a quote there would end the
// argument).
bool SafeUrl(const std::string& url) {
  const std::string lower = Lower(url.substr(0, 8));
  if (lower.rfind("https://", 0) != 0 && lower.rfind("http://", 0) != 0) return false;
  if (url.size() > 2048) return false;
  for (const char c : url) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u <= 0x20 || u >= 0x7F || c == '"' || c == '\\' || c == '<' || c == '>' || c == '`' || c == '^' ||
        c == '|') {
      return false;
    }
  }
  return true;
}

bool OnWine() {
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  return ntdll && GetProcAddress(ntdll, "wine_get_version");
}

// What to do by hand when the game can't (the start screen's / F1's "Open in browser" item then
// extracting the archive's replace folder into textures - see their help texts).
std::string ManualHint() {
  return OnWine() ? " - or use Open in browser and extract it by hand (file manager)"
                  : " - or use Open in browser and extract it by hand";
}

// Google Drive: the file id of a share / open / download link ("" = not a Drive link).
std::string DriveFileId(const std::string& url) {
  const std::string lower = Lower(url);
  const size_t scheme = lower.find("://");
  if (scheme == std::string::npos) return {};
  const size_t host_end = lower.find_first_of("/?#", scheme + 3);
  const std::string host = lower.substr(scheme + 3, host_end - (scheme + 3));
  if (host != "drive.google.com" && host != "docs.google.com" &&
      host != "drive.usercontent.google.com") {
    return {};
  }
  size_t start = std::string::npos;
  if (const size_t d = url.find("/file/d/"); d != std::string::npos) {
    start = d + 8;
  } else {
    for (const char* key : {"?id=", "&id="}) {
      if (const size_t q = url.find(key); q != std::string::npos) {
        start = q + 4;
        break;
      }
    }
  }
  if (start == std::string::npos) return {};
  std::string id;
  for (size_t i = start; i < url.size(); ++i) {
    const char c = url[i];
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') break;
    id += c;
  }
  return id.size() >= 10 ? id : std::string();
}

// The direct download of a Drive file; confirm=t skips the "can't scan this file for viruses"
// page of big files.
std::string DriveDownloadUrl(const std::string& id) {
  return "https://drive.usercontent.google.com/download?id=" + id + "&export=download&confirm=t";
}

std::string HtmlAttribute(const std::string& tag, const std::string& name) {
  const std::string key = name + "=\"";
  const size_t at = tag.find(key);
  if (at == std::string::npos) return {};
  const size_t end = tag.find('"', at + key.size());
  return end == std::string::npos ? std::string() : tag.substr(at + key.size(), end - at - key.size());
}

// A web page came back instead of the file. Drive's virus-scan warning has a form that leads to
// the file: `next` gets its link. Anything else: the error to show.
std::string WebPageError(const std::string& page, uint32_t status, std::string& next) {
  next.clear();
  if (const size_t form = page.find("id=\"download-form\""); form != std::string::npos) {
    const size_t open = page.rfind("<form", form);
    const size_t close = page.find("</form>", form);
    if (open != std::string::npos && close != std::string::npos) {
      const std::string action = HtmlAttribute(page.substr(open, page.find('>', open) - open), "action");
      std::string query;
      for (size_t at = page.find("<input", open); at != std::string::npos && at < close;
           at = page.find("<input", at + 6)) {
        const std::string tag = page.substr(at, page.find('>', at) - at);
        if (HtmlAttribute(tag, "type") != "hidden") continue;
        const std::string name = HtmlAttribute(tag, "name");
        const std::string value = HtmlAttribute(tag, "value");
        if (name.empty()) continue;
        query += (query.empty() ? "?" : "&") + name + "=" + value;
      }
      if (action.rfind("https://", 0) == 0 && !query.empty()) {
        next = action + query;
        if (SafeUrl(next)) return {};
        next.clear();
      }
    }
  }
  const std::string lower = Lower(page);
  if (lower.find("quota exceeded") != std::string::npos ||
      lower.find("too many users have viewed or downloaded") != std::string::npos ||
      lower.find("download quota") != std::string::npos) {
    return "Google Drive's download limit for the pack is reached for today - try again later" +
           ManualHint();
  }
  if (status == 429 || lower.find("/sorry/") != std::string::npos ||
      lower.find("unusual traffic") != std::string::npos) {
    return "Google Drive is limiting downloads from your connection - try again later" +
           ManualHint();
  }
  if (lower.find("servicelogin") != std::string::npos ||
      lower.find("you need access") != std::string::npos) {
    return "the Google Drive file isn't shared for everyone with the link";
  }
  if (status == 404 || lower.find("not found") != std::string::npos) {
    return "the pack isn't at the link any more (not found)";
  }
  return "the link gave a web page instead of the pack" + ManualHint();
}

// ------------------------------------------------------------------------------------- HTTP

bool IsWebPage(HINTERNET request) {
  wchar_t type[128] = {};
  DWORD type_size = sizeof(type) - sizeof(wchar_t);
  return WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                             type, &type_size, WINHTTP_NO_HEADER_INDEX) &&
         _wcsnicmp(type, L"text/html", 9) == 0;
}

// One GET into `file` (appended from `offset` with a Range request when the server takes it).
// `progress(bytes in the file)`. Returns "" or an error. A web page (text/html) instead of the
// file never touches `file`: it goes into `page` (with its status) and the error is "web page".
std::string WinHttpDownload(const std::wstring& url, const fs::path& file, uint64_t offset,
                            DWORD access_type, const std::function<bool(uint64_t)>& progress,
                            std::string& page, uint32_t& page_status) {
  URL_COMPONENTS parts = {};
  parts.dwStructSize = sizeof(parts);
  wchar_t host[256] = {}, path[4096] = {}, extra[4096] = {};
  parts.lpszHostName = host;
  parts.dwHostNameLength = DWORD(std::size(host));
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = DWORD(std::size(path));
  parts.lpszExtraInfo = extra;
  parts.dwExtraInfoLength = DWORD(std::size(extra));
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return "bad URL";
  HINTERNET session = WinHttpOpen(L"burstlimit-texture-pack", access_type, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return "WinHTTP unavailable";
  // TLS 1.2 + 1.3 (1.3 isn't known before Windows 11 / Server 2022: then 1.2 alone).
  DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000 /* TLS1_3 */;
  if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
    protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
  }
  WinHttpSetTimeouts(session, 15000, 15000, 30000, 60000);
  std::string error;
  HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
  HINTERNET request = nullptr;
  if (connection) {
    const std::wstring object = std::wstring(path) + extra;
    request = WinHttpOpenRequest(connection, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
  }
  if (!request) {
    error = "can't connect";
  } else {
    std::wstring headers = L"Accept: application/octet-stream\r\n";
    if (offset) headers += L"Range: bytes=" + std::to_wstring(offset) + L"-\r\n";
    DWORD status = 0, status_size = sizeof(status);
    if (!WinHttpSendRequest(request, headers.c_str(), DWORD(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0,
                            0) ||
        !WinHttpReceiveResponse(request, nullptr) ||
        !WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                             WINHTTP_NO_HEADER_INDEX)) {
      error = "no answer (error " + std::to_string(GetLastError()) + ")";
    } else if (status == 416 && offset) {
      error.clear();  // already complete
    } else if (IsWebPage(request)) {
      // A web page (Drive's virus-scan warning, quota / sign-in page): read it, keep the file.
      page.clear();
      page_status = status;
      std::vector<char> chunk(64 << 10);
      for (DWORD read = 0; page.size() < (512u << 10) &&
                           WinHttpReadData(request, chunk.data(), DWORD(chunk.size()), &read) &&
                           read;) {
        page.append(chunk.data(), read);
      }
      error = "web page";
    } else if (status != 200 && status != 206) {
      error = "the server answered " + std::to_string(status);
    } else {
      // 200 to a Range request: the whole file again.
      const bool append = status == 206;
      if (offset) {
        REXLOG_INFO("Texture pack: resuming at {} bytes - {}", offset,
                    append ? "the server continues (206)" : "the server starts over (200)");
      }
      std::ofstream out(file, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
      uint64_t have = append ? offset : 0;
      std::vector<char> chunk(1 << 20);
      if (!out) error = "can't write " + rex::path_to_utf8(file);
      while (error.empty()) {
        DWORD read = 0;
        if (!WinHttpReadData(request, chunk.data(), DWORD(chunk.size()), &read)) {
          error = "the connection broke (error " + std::to_string(GetLastError()) + ")";
          break;
        }
        if (!read) break;
        if (!out.write(chunk.data(), read)) {
          error = "can't write " + rex::path_to_utf8(file) + " (disk full?)";
          break;
        }
        have += read;
        if (!progress(have)) {
          error = "cancelled";
          break;
        }
      }
    }
  }
  if (request) WinHttpCloseHandle(request);
  if (connection) WinHttpCloseHandle(connection);
  WinHttpCloseHandle(session);
  return error;
}

// The system curl.exe (Windows 10 1803+), when WinHTTP can't (old TLS stacks, odd proxies).
std::string CurlDownload(const std::string& url, const fs::path& file,
                         const std::function<bool(uint64_t)>& progress) {
  wchar_t system[MAX_PATH] = {};
  GetSystemDirectoryW(system, MAX_PATH);
  const fs::path curl = fs::path(system) / "curl.exe";
  std::error_code ec;
  if (!fs::exists(curl, ec)) return "no curl.exe";
  std::wstring command = L"\"" + curl.wstring() +
                         L"\" -L -f -s -S --retry 3 -C - -H \"Accept: application/octet-stream\" "
                         L"-o \"" + file.wstring() + L"\" \"" + Widen(url) + L"\"";
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      nullptr, &startup, &process)) {
    return "can't start curl.exe";
  }
  bool cancelled = false;
  while (WaitForSingleObject(process.hProcess, 250) == WAIT_TIMEOUT) {
    const uint64_t have = fs::exists(file, ec) ? fs::file_size(file, ec) : 0;
    if (!progress(have)) {
      TerminateProcess(process.hProcess, 1);
      cancelled = true;
      break;
    }
  }
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (cancelled) return "cancelled";
  return code == 0 ? std::string() : "curl.exe failed (" + std::to_string(code) + ")";
}

// Downloads `url` into `file`, resuming what's there. Proxy: automatic, the system default, none;
// then curl.exe.
std::string Download(std::string url, const fs::path& file,
                     const std::function<bool(uint64_t)>& progress) {
  std::string error;
  int pages = 0;
  for (DWORD access : {DWORD(WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY),
                       DWORD(WINHTTP_ACCESS_TYPE_DEFAULT_PROXY),
                       DWORD(WINHTTP_ACCESS_TYPE_NO_PROXY)}) {
    for (;;) {
      std::error_code ec;
      const uint64_t offset = fs::exists(file, ec) ? fs::file_size(file, ec) : 0;
      std::string page;
      uint32_t page_status = 0;
      error = WinHttpDownload(Widen(url), file, offset, access, progress, page, page_status);
      if (error != "web page") break;
      // A web page: the server answered, so no other proxy / curl.exe. Drive's virus-scan
      // warning leads to the file (followed twice at most); anything else is the error.
      std::string next;
      error = WebPageError(page, page_status, next);
      if (!next.empty() && ++pages <= 2) {
        REXLOG_INFO("Texture pack: Google Drive's download page -> {}", next);
        url = next;
        continue;
      }
      if (error.empty()) error = "the link keeps giving a web page instead of the pack" + ManualHint();
      REXLOG_WARN("Texture pack: {} - web page (HTTP {}): {}", url, page_status, error);
      return error;
    }
    if (error.empty() || error == "cancelled") return error;
    REXLOG_WARN("Texture pack: {} - {}", url, error);
  }
  const std::string curl_error = CurlDownload(url, file, progress);
  if (curl_error.empty() || curl_error == "cancelled") return curl_error;
  REXLOG_WARN("Texture pack: curl.exe: {}", curl_error);
  return error;
}

std::string DownloadText(const std::string& url, std::string& text) {
  wchar_t temp_dir[MAX_PATH] = {};
  GetTempPathW(MAX_PATH, temp_dir);
  const fs::path file = fs::path(temp_dir) / "burstlimit_texture_pack_catalog.toml";
  std::error_code ec;
  fs::remove(file, ec);
  const std::string error =
      Download(url, file, [](uint64_t have) { return have < (4u << 20); });
  if (!error.empty()) return error;
  std::ifstream in(file, std::ios::binary);
  text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  in.close();
  fs::remove(file, ec);
  return {};
}

// ------------------------------------------------------------------------------------- steps

std::string ReadCatalog(const std::string& url, PackInfo& pack) {
  if (!SafeUrl(url)) return "texture_pack_url must be an http(s) link without spaces or quotes";
  const std::string format = FormatFromName(url);
  const std::string drive_id = DriveFileId(url);
  if (format != "toml") {
    // One archive: texture_pack_size / _sha256 / _credit describe it. A Drive link has no file
    // name: the format is read from the download's first bytes.
    pack.format = drive_id.empty() ? format : std::string();
    pack.parts = {drive_id.empty() ? url : DriveDownloadUrl(drive_id)};
    pack.size = uint64_t(std::max<int64_t>(REXCVAR_GET(texture_pack_size), 0));
    pack.sha256 = Lower(REXCVAR_GET(texture_pack_sha256));
    pack.credit = REXCVAR_GET(texture_pack_credit);
    // Another link with the built-in pack's size / SHA-256 left in: not checked against them.
    if (drive_id != DriveFileId(BURSTLIMIT_PACK_URL)) {
      if (pack.size == uint64_t(BURSTLIMIT_PACK_SIZE)) pack.size = 0;
      if (pack.sha256 == BURSTLIMIT_PACK_SHA256) pack.sha256.clear();
    }
    if (drive_id.empty() && format.empty()) {
      return "texture_pack_url isn't a .zip / .rar / .7z / .toml or Google Drive link";
    }
    return {};
  }
  std::string text;
  if (std::string error = DownloadText(url, text); !error.empty()) {
    return "can't read the pack catalog: " + error;
  }
  try {
    const toml::table catalog = toml::parse(text);
    const toml::table* entry = catalog["pack"].as_table();
    if (!entry) return "the catalog has no [pack]";
    pack.name = (*entry)["name"].value_or(pack.name);
    pack.format = Lower((*entry)["format"].value_or(std::string()));
    pack.size = uint64_t((*entry)["size"].value_or(int64_t(0)));
    pack.extracted_size = uint64_t((*entry)["extracted_size"].value_or(int64_t(0)));
    pack.files = uint32_t((*entry)["files"].value_or(int64_t(0)));
    pack.sha256 = Lower((*entry)["sha256"].value_or(std::string()));
    pack.credit = (*entry)["credit"].value_or(std::string());
    const std::string repo = (*entry)["repo"].value_or(std::string());
    if (const toml::array* parts = (*entry)["parts"].as_array()) {
      for (const toml::node& part : *parts) {
        if (auto id = part.value<int64_t>(); id && !repo.empty()) {
          pack.parts.push_back("https://api.github.com/repos/" + repo + "/releases/assets/" +
                               std::to_string(*id));
        } else if (auto link = part.value<std::string>()) {
          pack.parts.push_back(*link);
        }
      }
    } else if (auto link = (*entry)["url"].value<std::string>()) {
      pack.parts.push_back(*link);
    }
  } catch (const toml::parse_error& e) {
    return std::string("the pack catalog can't be read: ") + std::string(e.description());
  }
  if (pack.parts.empty()) return "the pack catalog has no url / parts";
  for (std::string& part : pack.parts) {
    if (!SafeUrl(part)) return "the pack catalog has a link that isn't a plain http(s) link";
    if (const std::string id = DriveFileId(part); !id.empty()) part = DriveDownloadUrl(id);
  }
  if (pack.format.empty()) pack.format = FormatFromName(pack.parts.front());
  if (!pack.format.empty() && pack.format != "zip" && pack.format != "rar" && pack.format != "7z") {
    return "the pack's format must be zip, rar or 7z";
  }
  return {};
}

std::string Sha256File(const fs::path& file, Job& job) {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
  std::string hex;
  if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
    std::ifstream in(file, std::ios::binary);
    std::vector<char> chunk(4 << 20);
    uint64_t done = 0;
    while (in && !job.stop) {
      in.read(chunk.data(), std::streamsize(chunk.size()));
      const std::streamsize got = in.gcount();
      if (got <= 0) break;
      BCryptHashData(hash, reinterpret_cast<PUCHAR>(chunk.data()), ULONG(got), 0);
      done += uint64_t(got);
      job.done = done;
    }
    uint8_t digest[32];
    if (!job.stop && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0) {
      char text[65];
      for (int i = 0; i < 32; ++i) std::snprintf(text + i * 2, 3, "%02x", digest[i]);
      hex = text;
    }
    BCryptDestroyHash(hash);
  }
  BCryptCloseAlgorithmProvider(algorithm, 0);
  return hex;
}

// zip / rar / 7z from the file's first bytes ("" = none of them).
std::string DetectFormat(const fs::path& file) {
  char head[8] = {};
  std::ifstream in(file, std::ios::binary);
  in.read(head, sizeof(head));
  if (!std::memcmp(head, "PK\x03\x04", 4)) return "zip";
  if (!std::memcmp(head, "Rar!\x1a\x07", 6)) return "rar";
  if (!std::memcmp(head, "7z\xBC\xAF\x27\x1C", 6)) return "7z";
  return {};
}

// An archive entry's path as a relative path under the extraction folder; empty = refused
// (absolute, a drive / stream, "..").
fs::path SafeRelativePath(const std::wstring& name) {
  if (name.empty() || name[0] == L'/' || name[0] == L'\\') return {};
  fs::path relative;
  size_t start = 0;
  while (start <= name.size()) {
    size_t end = name.find_first_of(L"/\\", start);
    if (end == std::wstring::npos) end = name.size();
    const std::wstring part = name.substr(start, end - start);
    if (part == L"..") return {};
    if (part.find(L':') != std::wstring::npos) return {};
    if (!part.empty() && part != L".") relative /= part;
    start = end + 1;
  }
  return relative;
}

#if defined(BURSTLIMIT_HAVE_LIBARCHIVE)
// Extraction in the game (libarchive, BSD licence): only regular files, under `folder`.
// Progress: bytes of the archive read (job.total = its size).
std::string ExtractLibarchive(const fs::path& archive_path, const fs::path& folder, Job& job) {
  struct archive* reader = archive_read_new();
  archive_read_support_format_rar5(reader);
  archive_read_support_format_rar(reader);
  archive_read_support_format_zip(reader);
  archive_read_support_format_7zip(reader);
  std::string error;
  if (archive_read_open_filename_w(reader, archive_path.c_str(), 1 << 20) != ARCHIVE_OK) {
    error = archive_error_string(reader) ? archive_error_string(reader) : "can't open it";
    archive_read_free(reader);
    return error;
  }
  uint64_t files = 0, refused = 0;
  struct archive_entry* entry = nullptr;
  for (;;) {
    if (job.stop) {
      error = "cancelled";
      break;
    }
    const int result = archive_read_next_header(reader, &entry);
    if (result == ARCHIVE_EOF) break;
    if (result < ARCHIVE_WARN) {
      error = archive_error_string(reader) ? archive_error_string(reader) : "damaged archive";
      break;
    }
    if (archive_entry_filetype(entry) != AE_IFREG) continue;
    std::wstring name;
    if (const wchar_t* wide = archive_entry_pathname_w(entry)) {
      name = wide;
    } else if (const char* utf8 = archive_entry_pathname_utf8(entry)) {
      name = Widen(utf8);
    }
    const fs::path relative = SafeRelativePath(name);
    if (relative.empty()) {
      ++refused;
      continue;
    }
    const fs::path target = folder / relative;
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    if (!out) {
      error = "can't write " + rex::path_to_utf8(target);
      break;
    }
    int64_t written = 0;
    for (;;) {
      const void* block = nullptr;
      size_t size = 0;
      la_int64_t offset = 0;
      const int data = archive_read_data_block(reader, &block, &size, &offset);
      if (data == ARCHIVE_EOF) break;
      if (data < ARCHIVE_WARN) {
        error = archive_error_string(reader) ? archive_error_string(reader) : "damaged archive";
        break;
      }
      if (offset != written) out.seekp(std::streamoff(offset));
      if (size && !out.write(static_cast<const char*>(block), std::streamsize(size))) {
        error = "can't write " + rex::path_to_utf8(target) + " (disk full?)";
        break;
      }
      written = offset + int64_t(size);
      job.done = uint64_t(archive_filter_bytes(reader, -1));
      if (job.stop) {
        error = "cancelled";
        break;
      }
    }
    if (!error.empty()) break;
    ++files;
  }
  archive_read_free(reader);
  if (refused) REXLOG_WARN("Texture pack: {} archive entries with unsafe paths skipped", refused);
  if (error.empty()) REXLOG_INFO("Texture pack: {} file(s) extracted (libarchive)", files);
  return error;
}
#endif

// tar.exe -xvf archive -C folder; progress = lines tar writes (one per file).
std::string Extract(const fs::path& archive, const fs::path& folder, Job& job) {
  wchar_t system[MAX_PATH] = {};
  GetSystemDirectoryW(system, MAX_PATH);
  const fs::path tar = fs::path(system) / "tar.exe";
  std::error_code ec;
  if (!fs::exists(tar, ec)) {
    return "no tar.exe on this system";
  }
  SECURITY_ATTRIBUTES inherit = {sizeof(inherit), nullptr, TRUE};
  HANDLE read_pipe = nullptr, write_pipe = nullptr;
  if (!CreatePipe(&read_pipe, &write_pipe, &inherit, 0)) return "can't start tar.exe";
  SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);
  HANDLE null_input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                                  OPEN_EXISTING, 0, nullptr);
  // Only these two handles go to tar.exe (not every inheritable handle of the game).
  HANDLE inherited[2] = {write_pipe, null_input};
  SIZE_T attribute_size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_size);
  std::vector<uint8_t> attribute_buffer(attribute_size);
  auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_buffer.data());
  InitializeProcThreadAttributeList(attributes, 1, 0, &attribute_size);
  UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                            null_input != INVALID_HANDLE_VALUE ? sizeof(inherited)
                                                               : sizeof(HANDLE),
                            nullptr, nullptr);
  std::wstring command = L"\"" + tar.wstring() + L"\" -xvf \"" + archive.wstring() + L"\" -C \"" +
                         folder.wstring() + L"\"";
  STARTUPINFOEXW startup = {};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdOutput = write_pipe;
  startup.StartupInfo.hStdError = write_pipe;
  startup.StartupInfo.hStdInput = null_input;
  startup.lpAttributeList = attributes;
  PROCESS_INFORMATION process = {};
  const BOOL started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                                      CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                      nullptr, &startup.StartupInfo, &process);
  DeleteProcThreadAttributeList(attributes);
  CloseHandle(write_pipe);
  if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);
  if (!started) {
    CloseHandle(read_pipe);
    return "can't start tar.exe";
  }
  // Reads what tar.exe prints (a line per file) until it has exited and the pipe is empty -
  // never blocked on the pipe itself.
  std::string last_line, line;
  char buffer[4096];
  uint64_t lines = 0;
  for (;;) {
    const bool exited = WaitForSingleObject(process.hProcess, 50) == WAIT_OBJECT_0;
    for (;;) {
      DWORD available = 0, read = 0;
      if (!PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &available, nullptr) || !available ||
          !ReadFile(read_pipe, buffer, std::min<DWORD>(available, sizeof(buffer)), &read,
                    nullptr) ||
          !read) {
        break;
      }
      for (DWORD i = 0; i < read; ++i) {
        if (buffer[i] == '\n') {
          ++lines;
          job.done = lines;
          if (!line.empty()) last_line = line;
          line.clear();
        } else if (buffer[i] != '\r' && line.size() < 512) {
          line += buffer[i];
        }
      }
    }
    if (exited) break;
    if (job.stop) TerminateProcess(process.hProcess, 1);
  }
  CloseHandle(read_pipe);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (job.stop) return "cancelled";
  return code == 0 ? std::string() : "tar.exe couldn't extract it (" + last_line + ")";
}

// libarchive in the game first (RAR5 everywhere, Wine / Proton too), then the system tar.exe.
std::string ExtractArchive(const fs::path& archive, const fs::path& folder, Job& job,
                           uint32_t files) {
  std::string first_error;
#if defined(BURSTLIMIT_HAVE_LIBARCHIVE)
  {
    std::error_code ec;
    std::lock_guard<std::mutex> lock(job.mutex);
    job.total = fs::file_size(archive, ec);
    job.done = 0;
  }
  first_error = ExtractLibarchive(archive, folder, job);
  if (first_error.empty() || first_error == "cancelled") return first_error;
  REXLOG_WARN("Texture pack: libarchive: {} - trying tar.exe", first_error);
  std::error_code ec;
  fs::remove_all(folder, ec);
  fs::create_directories(folder, ec);
#endif
  {
    std::lock_guard<std::mutex> lock(job.mutex);
    job.total = files;
    job.done = 0;
  }
  const std::string error = Extract(archive, folder, job);
  if (error.empty() || error == "cancelled") return error;
  return "can't extract the pack (" + (first_error.empty() ? error : first_error) + ")" +
         ManualHint();
}

bool IsHashName(const fs::path& path) {
  const std::string ext = Lower(path.extension().string());
  if (ext != ".png" && ext != ".dds") return false;
  const std::string stem = path.stem().string();
  if (stem.size() < 16) return false;
  return std::all_of(stem.begin(), stem.begin() + 16,
                     [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

// Moves the pack's images (the folder of the extraction with the most <hash16>.png / .dds) into
// textures\replace. Returns how many.
size_t MoveImages(const fs::path& extracted, const fs::path& replace) {
  std::error_code ec;
  std::unordered_map<std::wstring, size_t> counts;
  for (auto it = fs::recursive_directory_iterator(extracted, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_regular_file(ec) && IsHashName(it->path())) {
      ++counts[it->path().parent_path().wstring()];
    }
  }
  if (counts.empty()) return 0;
  const fs::path source =
      std::max_element(counts.begin(), counts.end(),
                       [](const auto& a, const auto& b) { return a.second < b.second; })
          ->first;
  fs::create_directories(replace, ec);
  size_t moved = 0;
  for (const auto& entry : fs::directory_iterator(source, ec)) {
    if (!IsHashName(entry.path())) continue;
    const fs::path target = replace / entry.path().filename();
    if (MoveFileExW(entry.path().c_str(), target.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
      ++moved;
    }
  }
  return moved;
}

void SetState(Job& job, BurstLimitTexPackStatus::State state, uint64_t total = 0) {
  std::lock_guard<std::mutex> lock(job.mutex);
  job.state = state;
  job.done = 0;
  job.total = total;
}

void Fail(Job& job, const std::string& error) {
  REXLOG_ERROR("Texture pack: {}", error);
  std::lock_guard<std::mutex> lock(job.mutex);
  job.state = BurstLimitTexPackStatus::State::kError;
  job.error = error;
}

void Run(std::string url, std::function<void()> save_config) {
  Job& job = GetJob();
  using State = BurstLimitTexPackStatus::State;
  const fs::path textures = TexturesFolder();
  const fs::path work = textures / "download";
  std::error_code ec;

  // 1. What to download.
  SetState(job, State::kChecking);
  PackInfo pack;
  if (std::string error = ReadCatalog(url, pack); !error.empty()) return Fail(job, error);
  {
    std::lock_guard<std::mutex> lock(job.mutex);
    job.name = pack.name;
    job.credit = pack.credit;
  }
  REXLOG_INFO("Texture pack: {} - {} part(s), {} bytes, {}", pack.name, pack.parts.size(),
              pack.size, pack.format);
  fs::create_directories(work, ec);
  if (ec) return Fail(job, "can't make " + rex::path_to_utf8(work));

  // 2. Room for the archive, the files and the fast copy (about the files' size again): at most
  // the archive + its files (extracting) or the files + the fast copy (the archive is gone then).
  {
    uint64_t have = 0;
    for (const auto& entry : fs::directory_iterator(work, ec)) {
      if (entry.is_regular_file(ec)) have += entry.file_size(ec);
    }
    const uint64_t extracted = pack.extracted_size ? pack.extracted_size : pack.size;
    const uint64_t peak = std::max(pack.size + extracted, extracted * 2) + (uint64_t(1) << 30);
    const uint64_t needed = peak > have ? peak - have : 0;
    const fs::space_info space = fs::space(textures, ec);
    if (!ec && pack.size && space.available < needed) {
      char text[256];
      std::snprintf(text, sizeof(text),
                    "not enough free disk space: %.1f GB needed, %.1f GB free on the textures "
                    "folder's drive",
                    double(needed) / double(1ull << 30), double(space.available) / double(1ull << 30));
      return Fail(job, text);
    }
  }

  // 3. Download every part (resumed if partly there), then join them.
  // (A Drive link has no format yet: "pack.archive", the format comes from its first bytes.)
  const std::string extension = pack.format.empty() ? std::string("archive") : pack.format;
  const fs::path archive = work / ("pack." + extension);
  if (!fs::exists(archive, ec) || (pack.size && fs::file_size(archive, ec) != pack.size)) {
    SetState(job, State::kDownloading, pack.size);
    uint64_t before = 0;  // bytes of the parts already done
    std::vector<fs::path> part_files;
    for (size_t i = 0; i < pack.parts.size(); ++i) {
      const fs::path part = work / ("pack." + extension + ".part" + std::to_string(i + 1));
      part_files.push_back(part);
      const fs::path done_mark = fs::path(part).concat(L".done");
      if (!fs::exists(done_mark, ec)) {
        REXLOG_INFO("Texture pack: downloading part {} of {}", i + 1, pack.parts.size());
        const std::string error = Download(pack.parts[i], part, [&job, before](uint64_t have) {
          job.done = before + have;
          return !job.stop.load();
        });
        if (!error.empty()) {
          // (Google Drive's own errors say what happened; the others get "download failed".)
          const bool web_page = error.rfind("Google Drive", 0) == 0 ||
                                error.rfind("the link", 0) == 0 || error.rfind("the pack", 0) == 0 ||
                                error.rfind("the Google", 0) == 0;
          return Fail(job, web_page ? error : "download failed: " + error);
        }
        std::ofstream(done_mark).put('1');
      }
      before += fs::file_size(part, ec);
      job.done = before;
    }
    // Joined: the first part becomes the archive, the others are appended.
    fs::rename(part_files.front(), archive, ec);
    if (ec) return Fail(job, "can't make " + rex::path_to_utf8(archive));
    for (size_t i = 1; i < part_files.size(); ++i) {
      std::ofstream out(archive, std::ios::binary | std::ios::app);
      std::ifstream in(part_files[i], std::ios::binary);
      if (!(out << in.rdbuf())) return Fail(job, "can't join the downloaded parts (disk full?)");
      in.close();
      fs::remove(part_files[i], ec);
    }
    for (const fs::path& part : part_files) fs::remove(fs::path(part).concat(L".done"), ec);
    if (pack.size && fs::file_size(archive, ec) != pack.size) {
      const uint64_t got = fs::file_size(archive, ec);
      fs::remove(archive, ec);
      return Fail(job, "the download has " + std::to_string(got) + " bytes, the pack has " +
                           std::to_string(pack.size) + " - try again");
    }
  }

  // 4. Check it.
  const std::string format = DetectFormat(archive);
  if (format.empty() || (!pack.format.empty() && format != pack.format)) {
    fs::remove(archive, ec);
    return Fail(job, "the download isn't a " + (pack.format.empty() ? std::string("zip / rar / 7z")
                                                                    : pack.format) +
                         " archive - try again");
  }
  if (!pack.sha256.empty()) {
    SetState(job, State::kVerifying, fs::file_size(archive, ec));
    const std::string sha = Sha256File(archive, job);
    if (job.stop) return Fail(job, "cancelled");
    if (sha != pack.sha256) {
      fs::remove(archive, ec);
      return Fail(job, "the download is damaged (SHA-256 doesn't match) - try again");
    }
  }

  // 5. Extract into a folder of its own, then move the images into textures\replace.
  SetState(job, State::kExtracting, pack.files);
  const fs::path extracted = work / "extract";
  fs::remove_all(extracted, ec);
  fs::create_directories(extracted, ec);
  REXLOG_INFO("Texture pack: extracting the {} archive", format);
  if (std::string error = ExtractArchive(archive, extracted, job, pack.files); !error.empty()) {
    return Fail(job, error);
  }
  const size_t moved = MoveImages(extracted, textures / "replace");
  fs::remove_all(extracted, ec);
  if (!moved) return Fail(job, "the archive has no <hash>.png / .dds texture files");
  fs::remove(archive, ec);
  REXLOG_INFO("Texture pack: {} image(s) installed in {}", moved,
              rex::path_to_utf8(textures / "replace"));
  rex::cvar::SetFlagByName("texture_replace_enabled", "true");
  if (save_config) save_config();

  // 6. The fast-loading copy.
  SetState(job, State::kPreparing);
  texture_pack::PrepareFolder(textures);
  for (;;) {
    const texture_pack::Progress progress = texture_pack::GetProgress();
    if (progress.state == texture_pack::Progress::State::kError) {
      // The pack works without it (slower loads).
      REXLOG_WARN("Texture pack: no fast copy - {}", progress.message);
      break;
    }
    if (progress.state == texture_pack::Progress::State::kDone ||
        progress.state == texture_pack::Progress::State::kOff || job.stop) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
  SetState(job, State::kDone);
}

}  // namespace

bool BurstLimitTexPackConfigured() {
  return !REXCVAR_GET(texture_pack_url).empty();
}

// Starts the download / install (nothing when one is running or there's no URL).
void BurstLimitTexPackStart(std::function<void()> save_config) {
  Job& job = GetJob();
  const std::string url = REXCVAR_GET(texture_pack_url);
  if (url.empty() || job.running.exchange(true)) return;
  job.stop = false;
  {
    std::lock_guard<std::mutex> lock(job.mutex);
    job.error.clear();
  }
  std::thread([url, save_config = std::move(save_config)]() {
    Run(url, save_config);
    GetJob().running = false;
  }).detach();
}

// The pack's link in the browser (texture_pack_url: for Google Drive its page with a Download
// button) - the way round Drive's download limit, then extract the archive by hand.
void BurstLimitTexPackOpenPage() {
  const std::string url = REXCVAR_GET(texture_pack_url);
  if (!SafeUrl(url)) return;
  REXLOG_INFO("Texture pack: opening {} in the browser", url);
  ShellExecuteW(nullptr, L"open", Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// The pack author's page (texture_pack_credit_link) in the browser.
void BurstLimitTexPackOpenCreditLink() {
  const std::string url = REXCVAR_GET(texture_pack_credit_link);
  if (!SafeUrl(url)) return;
  REXLOG_INFO("Texture pack: opening the author's page {} in the browser", url);
  ShellExecuteW(nullptr, L"open", Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::string BurstLimitTexPackCreditLine(const BurstLimitTexPackStatus& status) {
  if (status.credit.empty()) return {};
  std::string line = "HD Texture Pack by " + status.credit;
  if (!status.credit_link.empty()) {
    // Without the scheme and the last slash: shorter, still what to type.
    std::string shown = status.credit_link;
    for (const char* scheme : {"https://", "http://"}) {
      if (shown.rfind(scheme, 0) == 0) {
        shown.erase(0, std::strlen(scheme));
        break;
      }
    }
    if (shown.size() > 1 && shown.back() == '/') shown.pop_back();
    line += " - " + shown;
  }
  return line;
}

void BurstLimitTexPackCancel() {
  GetJob().stop = true;
}

// The start screen calls this when it opens: with the pack in place and on, its fast copy is made
// while the screen is up.
void BurstLimitTexPackPrepareInstalled() {
  if (rex::cvar::GetFlagByName("texture_replace_enabled") != "true") return;
  const fs::path textures = TexturesFolder();
  if (PackInstalled(textures)) texture_pack::PrepareFolder(textures);
}

BurstLimitTexPackStatus BurstLimitTexPackGetStatus() {
  using State = BurstLimitTexPackStatus::State;
  Job& job = GetJob();
  BurstLimitTexPackStatus status;
  uint64_t done = job.done, total = job.total;
  {
    std::lock_guard<std::mutex> lock(job.mutex);
    status.state = job.state;
    status.error = job.error;
    status.credit = job.credit;
  }
  // Before the pack's details are read (the download not started yet): the credit of a single
  // archive link is texture_pack_credit (a .toml catalog brings its own once read).
  if (status.credit.empty() && BurstLimitTexPackConfigured() &&
      FormatFromName(REXCVAR_GET(texture_pack_url)) != "toml") {
    status.credit = REXCVAR_GET(texture_pack_credit);
  }
  if (!status.credit.empty() && SafeUrl(REXCVAR_GET(texture_pack_credit_link))) {
    status.credit_link = REXCVAR_GET(texture_pack_credit_link);
  }
  status.busy = job.running;
  const texture_pack::Progress cache = texture_pack::GetProgress();
  const bool converting = cache.state == texture_pack::Progress::State::kConverting ||
                          cache.state == texture_pack::Progress::State::kIndexing;
  if (status.state == State::kOff) {
    // Nothing started here: what's there.
    if (converting) {
      status.state = State::kPreparing;
    } else if (PackInstalled(TexturesFolder())) {
      status.state = State::kInstalled;
    } else if (BurstLimitTexPackConfigured()) {
      status.state = State::kAvailable;
    }
  }
  char text[256] = {};
  const double gb = double(1ull << 30);
  switch (status.state) {
    case State::kOff:
      break;
    case State::kAvailable:
      std::snprintf(text, sizeof(text), "Download HD Texture Pack");
      break;
    case State::kInstalled:
      std::snprintf(text, sizeof(text), "HD Texture Pack installed");
      break;
    case State::kChecking:
      std::snprintf(text, sizeof(text), "HD Texture Pack: checking...");
      break;
    case State::kDownloading:
      if (total) {
        status.fraction = std::min(1.0f, float(double(done) / double(total)));
        // GB for a real pack, MB for a small one.
        const double unit = total >= (1ull << 30) ? gb : double(1ull << 20);
        std::snprintf(text, sizeof(text), "Downloading  %d%%  (%.1f / %.1f %s)",
                      int(status.fraction * 100.0f), double(done) / unit, double(total) / unit,
                      total >= (1ull << 30) ? "GB" : "MB");
      } else {
        std::snprintf(text, sizeof(text), "Downloading HD textures  %.1f MB",
                      double(done) / double(1ull << 20));
      }
      break;
    case State::kVerifying:
      status.fraction = total ? float(double(done) / double(total)) : -1.0f;
      std::snprintf(text, sizeof(text), "Checking the download...  %d%%",
                    int(std::max(status.fraction, 0.0f) * 100.0f));
      break;
    case State::kExtracting:
      if (total) {
        status.fraction = std::min(1.0f, float(double(done) / double(total)));
        std::snprintf(text, sizeof(text), "Extracting HD textures  %d%%",
                      int(status.fraction * 100.0f));
      } else {
        std::snprintf(text, sizeof(text), "Extracting HD textures  %llu files",
                      (unsigned long long)done);
      }
      break;
    case State::kPreparing:
      if (cache.total) {
        status.fraction = float(double(cache.done) / double(cache.total));
        std::snprintf(text, sizeof(text),
                      "Preparing HD textures (one time)  %d%%",
                      int(status.fraction * 100.0f));
      } else {
        std::snprintf(text, sizeof(text), "Preparing HD textures (one time)...");
      }
      break;
    case State::kDone:
      std::snprintf(text, sizeof(text), "HD Texture Pack ready");
      break;
    case State::kError:
      std::snprintf(text, sizeof(text), "HD Texture Pack failed - try again");
      break;
  }
  status.text = text;
  return status;
}
