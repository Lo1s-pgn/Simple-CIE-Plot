#include "cie_viewer_ipc.h"

#include "cie_viewer_log.h"

#include <atomic>
#include <cerrno>
#include <string>
#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#else
#include <fcntl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <thread>
#endif

namespace {

std::atomic<bool>* s_run = nullptr;
std::atomic<bool>* s_connected = nullptr;
CieViewerIpcLineHandler s_handler;

#if !defined(_WIN32)
bool sendAllSocket(int fd, const char* data, size_t size) {
  if (fd < 0 || !data) return false;
  size_t totalSent = 0;
  while (totalSent < size) {
    const ssize_t sent = ::send(fd, data + totalSent, size - totalSent, 0);
    if (sent <= 0) {
      logViewerEvent(std::string("socket send failed after ") + std::to_string(totalSent) + "/" +
                     std::to_string(size) + " bytes: errno=" + std::to_string(errno));
      return false;
    }
    totalSent += static_cast<size_t>(sent);
  }
  return true;
}

void handleSocketClient(int client) {
  if (s_connected) {
    s_connected->store(true);
  }
  std::string buffer;
  char chunk[4096];
  for (;;) {
    const ssize_t nread = ::recv(client, chunk, sizeof(chunk), 0);
    if (nread <= 0) break;
    buffer.append(chunk, chunk + nread);
    size_t newline = std::string::npos;
    while ((newline = buffer.find('\n')) != std::string::npos) {
      std::string line = buffer.substr(0, newline);
      buffer.erase(0, newline + 1);
      const std::string reply = s_handler ? s_handler(line) : std::string();
      if (!reply.empty()) {
        sendAllSocket(client, reply.c_str(), reply.size());
      }
    }
  }
  if (!buffer.empty()) {
    logViewerEvent(std::string("Connection closed with unterminated payload bytes=") + std::to_string(buffer.size()));
  }
  ::close(client);
}
#endif

}

void cieViewerIpcInit(std::atomic<bool>* runFlag, std::atomic<bool>* connectedFlag, CieViewerIpcLineHandler onLine) {
  s_run = runFlag;
  s_connected = connectedFlag;
  s_handler = std::move(onLine);
}

#if defined(_WIN32)

void cieViewerIpcWakeShutdownPoke() {
  const std::string pipe = cieViewerPipePath();
  HANDLE h = CreateFileA(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    const char* msg = "{\"type\":\"shutdown\"}\n";
    DWORD written = 0;
    WriteFile(h, msg, static_cast<DWORD>(std::strlen(msg)), &written, nullptr);
    CloseHandle(h);
  }
}

DWORD WINAPI cieViewerIpcWin32ThreadProc(LPVOID ) {
  const std::string pipe = cieViewerPipePath();
  while (s_run && s_run->load()) {
    HANDLE pipeHandle = CreateNamedPipeA(pipe.c_str(),
                                          PIPE_ACCESS_DUPLEX,
                                          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                          4,
                                          16 << 20,
                                          16 << 20,
                                          0,
                                          nullptr);
    if (pipeHandle == INVALID_HANDLE_VALUE) return 0;
    BOOL connected = ConnectNamedPipe(pipeHandle, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
    if (connected) {
      if (s_connected) {
        s_connected->store(true);
      }
      std::string buffer;
      char chunk[4096];
      while (s_run && s_run->load()) {
        DWORD read = 0;
        if (!ReadFile(pipeHandle, chunk, sizeof(chunk), &read, nullptr) || read == 0) break;
        buffer.append(chunk, chunk + read);
        size_t newline = std::string::npos;
        while ((newline = buffer.find('\n')) != std::string::npos) {
          std::string line = buffer.substr(0, newline);
          buffer.erase(0, newline + 1);
          const std::string reply = s_handler ? s_handler(line) : std::string();
          if (!reply.empty()) {
            DWORD written = 0;
            WriteFile(pipeHandle, reply.c_str(), static_cast<DWORD>(reply.size()), &written, nullptr);
          }
        }
      }
    }
    DisconnectNamedPipe(pipeHandle);
    CloseHandle(pipeHandle);
  }
  return 0;
}

#else

void cieViewerIpcWakeShutdownPoke() {
  const std::string sock = cieViewerPipePath();
  int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) return;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock.c_str());
  if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
    const char* msg = "{\"type\":\"shutdown\"}\n";
    sendAllSocket(fd, msg, std::strlen(msg));
  }
  ::close(fd);
}

void cieViewerIpcPosixThreadProc() {
  const std::string sock = cieViewerPipePath();
  ::unlink(sock.c_str());
  const int server = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (server < 0) return;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock.c_str());
  if (::bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    ::close(server);
    return;
  }
  ::listen(server, 4);
  while (s_run && s_run->load()) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(server, &rfds);
    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 250000;
    const int ready = ::select(server + 1, &rfds, nullptr, nullptr, &tv);
    if (ready <= 0) continue;
    const int client = ::accept(server, nullptr, nullptr);
    if (client < 0) continue;
    std::thread([client]() { handleSocketClient(client); }).detach();
  }
  ::close(server);
  ::unlink(sock.c_str());
}

#endif

