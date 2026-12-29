#pragma once

#include <atomic>
#include <cstdlib>
#include <functional>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

// default socket/pipe; override with CIE_PLOT_PIPE (same as the OFX side)
inline std::string cieViewerPipePath() {
  const char* env = std::getenv("CIE_PLOT_PIPE");
  if (env && env[0] != '\0') return std::string(env);
#if defined(_WIN32)
  return "\\\\.\\pipe\\CIE_plot";
#else
  return "/tmp/cie_plot.sock";
#endif
}

using CieViewerIpcLineHandler = std::function<std::string(const std::string& line)>;

void cieViewerIpcInit(std::atomic<bool>* runFlag, std::atomic<bool>* connectedFlag, CieViewerIpcLineHandler onLine);


void cieViewerIpcWakeShutdownPoke();

#if defined(_WIN32)
DWORD WINAPI cieViewerIpcWin32ThreadProc(LPVOID ignored);
#else
void cieViewerIpcPosixThreadProc();
#endif

