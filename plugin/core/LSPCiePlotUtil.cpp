#include "LSPCiePlotUtil.h"

#include "LSPCiePlotConstants.h"
#include "log/LSPCiePlotLog.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
extern char** environ;
#endif

namespace LSPCiePlot {
std::string parentDir(const std::string& path) {
  const size_t p = path.find_last_of("/\\");
  if (p == std::string::npos) return std::string();
  return path.substr(0, p);
}

std::string filenameOnly(const std::string& path) {
  const size_t p = path.find_last_of("/\\");
  if (p == std::string::npos) return path;
  return path.substr(p + 1);
}

std::string joinPath(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  const char last = a.back();
  if (last == '/' || last == '\\') return a + b;
#if defined(_WIN32)
  return a + "\\" + b;
#else
  return a + "/" + b;
#endif
}

bool isAbsolutePath(const std::string& p) {
  if (p.empty()) return false;
#if defined(_WIN32)
  if (p.size() >= 2 && std::isalpha(static_cast<unsigned char>(p[0])) && p[1] == ':') return true;
  if (p.size() >= 2 && p[0] == '\\' && p[1] == '\\') return true;
  return false;
#else
  return p[0] == '/';
#endif
}

bool fileExistsForLaunch(const std::string& p) {
  if (p.empty()) return false;
#if defined(_WIN32)
  const DWORD attrs = GetFileAttributesA(p.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) return false;
  return (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
  return ::access(p.c_str(), X_OK) == 0;
#endif
}

std::string findBundleRootFromModule(const std::string& modulePath) {
  std::string current = parentDir(modulePath);
  while (!current.empty()) {
    const std::string name = filenameOnly(current);
    if (name.size() >= 11 && name.find(".ofx.bundle") != std::string::npos) {
      return current;
    }
    const std::string next = parentDir(current);
    if (next == current) break;
    current = next;
  }
  return std::string();
}

std::string pluginModulePath() {
#if defined(_WIN32)
  HMODULE module = nullptr;
  if (!GetModuleHandleExA(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          reinterpret_cast<LPCSTR>(&pluginModulePath),
          &module)) {
    return std::string();
  }
  char buf[MAX_PATH] = {0};
  const DWORD n = GetModuleFileNameA(module, buf, static_cast<DWORD>(sizeof(buf)));
  if (n == 0 || n >= sizeof(buf)) return std::string();
  return std::string(buf, n);
#else
  Dl_info info{};
  if (dladdr(reinterpret_cast<void*>(&pluginModulePath), &info) == 0 || info.dli_fname == nullptr) {
    return std::string();
  }
  return std::string(info.dli_fname);
#endif
}

bool cubeViewerDebugEnabled() {
  const char* lsp = std::getenv("LSP_CIE_PLOT_DEBUG_LOG");
  if (lsp && lsp[0] != '\0' && std::strcmp(lsp, "0") != 0) return true;
  const char* direct = std::getenv("CIE_PLOT_DEBUG_LOG");
  return direct && direct[0] != '\0' && std::strcmp(direct, "0") != 0;
}

void cubeViewerDebugLog(const std::string& msg) {
  if (!cubeViewerDebugEnabled()) return;
  LSPCiePlotLog::writeInfoLine(std::string("[LSP - Simple CIE Plot] ") + msg);
}

#if defined(_WIN32)
HANDLE openViewerPipeHandle(const std::string& pipe) {
  for (int attempt = 0; attempt < 12; ++attempt) {
    HANDLE pipeHandle = CreateFileA(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipeHandle != INVALID_HANDLE_VALUE) {
      DWORD mode = PIPE_READMODE_BYTE;
      SetNamedPipeHandleState(pipeHandle, &mode, nullptr, nullptr);
      return pipeHandle;
    }
    const DWORD err = GetLastError();
    if (err != ERROR_PIPE_BUSY) {
      cubeViewerDebugLog(std::string("CreateFile failed err=") + std::to_string(err));
      return INVALID_HANDLE_VALUE;
    }
    if (!WaitNamedPipeA(pipe.c_str(), 150)) {
      cubeViewerDebugLog(std::string("WaitNamedPipe timeout err=") + std::to_string(GetLastError()));
      break;
    }
  }
  return INVALID_HANDLE_VALUE;
}
#endif

uint64_t fnv1a64(const std::string& s) {
  uint64_t hash = 1469598103934665603ull;
  for (unsigned char c : s) {
    hash ^= static_cast<uint64_t>(c);
    hash *= 1099511628211ull;
  }
  return hash;
}

void wakePluginControlSocket(const std::string& path, const std::string& line) {
  if (path.empty()) return;
#if defined(_WIN32)
  HANDLE c = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (c == INVALID_HANDLE_VALUE) return;
  DWORD w = 0;
  WriteFile(c, line.data(), static_cast<DWORD>(line.size()), &w, nullptr);
  CloseHandle(c);
#else
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) return;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (path.size() >= sizeof(addr.sun_path)) {
    ::close(fd);
    return;
  }
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path.c_str());
  if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    ::close(fd);
    return;
  }
  size_t total = 0;
  while (total < line.size()) {
    const ssize_t sent = ::send(fd, line.data() + total, line.size() - total, MSG_NOSIGNAL);
    if (sent <= 0) break;
    total += static_cast<size_t>(sent);
  }
  ::close(fd);
#endif
}

std::string jsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out += c; break;
    }
  }
  return out;
}

bool extractJsonStringField(const std::string& json, const std::string& key, std::string* out) {
  if (!out) return false;
  const std::string token = "\"" + key + "\":\"";
  const size_t start = json.find(token);
  if (start == std::string::npos) return false;
  std::string value;
  bool escaped = false;
  for (size_t i = start + token.size(); i < json.size(); ++i) {
    const char c = json[i];
    if (escaped) {
      value.push_back(c);
      escaped = false;
      continue;
    }
    if (c == '\\') {
      escaped = true;
      continue;
    }
    if (c == '"') {
      *out = value;
      return true;
    }
    value.push_back(c);
  }
  return false;
}

std::string cubeViewerPipeName() {
  const char* env = std::getenv("CIE_PLOT_PIPE");
  if (env && env[0] != '\0') return std::string(env);
#if defined(_WIN32)
  return "\\\\.\\pipe\\CIE_plot";
#else
  return "/tmp/cie_plot.sock";
#endif
}

std::string viewerExecutableName() {
#if defined(_WIN32)
  return "CIE_plot_ChromaticityViewer.exe";
#else
  return "CIE_plot_ChromaticityViewer";
#endif
}

void openUrl(const std::string& url) {
#if defined(_WIN32)
  ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__APPLE__)
  pid_t pid = 0;
  const char* argv[] = {"open", url.c_str(), nullptr};
  posix_spawnp(&pid, "open", nullptr, nullptr, const_cast<char* const*>(argv), environ);
#else
  pid_t pid = 0;
  const char* argv[] = {"xdg-open", url.c_str(), nullptr};
  posix_spawnp(&pid, "xdg-open", nullptr, nullptr, const_cast<char* const*>(argv), environ);
#endif
}

#if defined(_WIN32)
bool launchPathWithShell(const std::string& path) {
  const INT_PTR result = reinterpret_cast<INT_PTR>(
      ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  return result > 32;
}

#else
bool spawnDetached(const std::vector<std::string>& args) {
  if (args.empty()) return false;
  std::vector<char*> argv;
  argv.reserve(args.size() + 1u);
  for (const auto& arg : args) {
    argv.push_back(const_cast<char*>(arg.c_str()));
  }
  argv.push_back(nullptr);
  pid_t pid = 0;
  return posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) == 0;
}

#endif

void openLogExternally() {
  const std::string path = LSPCiePlotLog::getLogPath();
  LSPCiePlotLog::ensureLogDirectoryExists(path);
  {
    std::ofstream touch(path, std::ios::app);
  }
#if defined(_WIN32)
  if (!launchPathWithShell(path)) LSP_CIE_PLOT_LOG_ERROR("open_log_failed");
#elif defined(__APPLE__)
  pid_t pid = 0;
  const char* argv[] = {"open", path.c_str(), nullptr};
  if (posix_spawnp(&pid, "open", nullptr, nullptr, const_cast<char* const*>(argv), environ) != 0)
    LSP_CIE_PLOT_LOG_ERROR("open_log_failed");
#else
  if (!spawnDetached({"xdg-open", path})) LSP_CIE_PLOT_LOG_ERROR("open_log_failed");
#endif
}
}

