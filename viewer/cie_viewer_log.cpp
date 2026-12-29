#include "cie_viewer_log.h"

#include "log/LSPCiePlotLog.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <unistd.h>
#endif

std::string viewerLogPath() {
  return LSPCiePlotLog::getLogPath();
}

std::string viewerExecutableDir() {
#if defined(_WIN32)
  char buf[MAX_PATH] = {0};
  const DWORD n = GetModuleFileNameA(nullptr, buf, static_cast<DWORD>(sizeof(buf)));
  if (n == 0 || n >= sizeof(buf)) return std::string();
  return std::filesystem::path(std::string(buf, n)).parent_path().string();
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  if (size == 0) return std::filesystem::current_path().string();
  std::vector<char> buf(size + 1u, '\0');
  if (_NSGetExecutablePath(buf.data(), &size) != 0) return std::filesystem::current_path().string();
  std::error_code ec;
  const std::filesystem::path resolved = std::filesystem::weakly_canonical(std::filesystem::path(buf.data()), ec);
  return (ec ? std::filesystem::path(buf.data()) : resolved).parent_path().string();
#else
  std::array<char, 4096> buf{};
  const ssize_t n = ::readlink("/proc/self/exe", buf.data(), buf.size() - 1u);
  if (n <= 0) return std::filesystem::current_path().string();
  buf[static_cast<std::size_t>(n)] = '\0';
  return std::filesystem::path(buf.data()).parent_path().string();
#endif
}

bool viewerDebugLogEnabled() {
  const char* direct = std::getenv("CIE_PLOT_DEBUG_LOG");
  if (direct && direct[0] != '\0' && std::strcmp(direct, "0") != 0) return true;
  const char* diagnostics = std::getenv("CIE_PLOT_DIAGNOSTICS");
  return diagnostics != nullptr && diagnostics[0] != '\0' && std::strcmp(diagnostics, "0") != 0;
}

void logViewerEvent(const std::string& msg) {
  if (!viewerDebugLogEnabled()) return;
  LSPCiePlotLog::writeInfoLine(std::string("[viewer] ") + msg);
}

bool viewerDiagnosticsEnabled() {
  const char* env = std::getenv("CIE_PLOT_DIAGNOSTICS");
  return env != nullptr && env[0] != '\0' && env[0] != '0';
}

bool viewerEnvFlagEnabled(const char* name, bool defaultValue) {
  const char* env = std::getenv(name);
  if (!env || env[0] == '\0') return defaultValue;
  switch (env[0]) {
    case '0':
    case 'f':
    case 'F':
    case 'n':
    case 'N':
      return false;
    default:
      return true;
  }
}

bool viewerCudaDisabled() {
  return viewerEnvFlagEnabled("CIE_PLOT_DISABLE_CUDA", false);
}

void logViewerDiagnostic(bool enabled, const std::string& msg) {
  if (!enabled) return;
  logViewerEvent(std::string("[diag] ") + msg);
}
