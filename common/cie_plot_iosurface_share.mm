#include "cie_plot_iosurface_share.h"
#include "cie_plot_resident_ipc.h"

#if defined(__APPLE__)

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>

#include <mach/mach.h>
#include <sys/fileport.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace CiePlotResident {
namespace {

struct PortHeader {
  uint32_t magic = 0;
  uint32_t surfaceId = 0;
};

std::mutex gMapMutex;
std::unordered_map<uint32_t, IOSurfaceRef> gSurfaces;
std::atomic<bool> gListen{false};
std::thread gListenThread;
int gListenFd = -1;

bool fillSockaddr(sockaddr_un* addr) {
  if (!addr) return false;
  std::memset(addr, 0, sizeof(*addr));
  addr->sun_family = AF_UNIX;
  const char* path = kIOSurfacePortSocketPath;
  if (std::strlen(path) >= sizeof(addr->sun_path)) return false;
  std::strncpy(addr->sun_path, path, sizeof(addr->sun_path) - 1);
  return true;
}

void stashSurface(uint32_t surfaceId, IOSurfaceRef surface) {
  if (surfaceId == 0 || surface == nullptr) return;
  std::lock_guard<std::mutex> lock(gMapMutex);
  auto it = gSurfaces.find(surfaceId);
  if (it != gSurfaces.end() && it->second != nullptr) {
    CFRelease(it->second);
  }
  gSurfaces[surfaceId] = surface;
}

void listenLoop(int fd) {
  while (gListen.load(std::memory_order_relaxed)) {
    PortHeader header{};
    char cmsgBuf[CMSG_SPACE(sizeof(int))];
    iovec iov{};
    iov.iov_base = &header;
    iov.iov_len = sizeof(header);
    msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsgBuf;
    msg.msg_controllen = sizeof(cmsgBuf);
    const ssize_t n = recvmsg(fd, &msg, 0);
    if (n < static_cast<ssize_t>(sizeof(header))) {
      if (!gListen.load(std::memory_order_relaxed)) break;
      continue;
    }
    if (header.magic != kIOSurfacePortMagic || header.surfaceId == 0) continue;
    int passedFd = -1;
    for (cmsghdr* cmsg = CMSG_FIRSTHDR(&msg); cmsg != nullptr; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
      if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS) {
        std::memcpy(&passedFd, CMSG_DATA(cmsg), sizeof(passedFd));
        break;
      }
    }
    if (passedFd < 0) continue;
    mach_port_t port = MACH_PORT_NULL;
    if (fileport_makeport(passedFd, &port) != 0 || port == MACH_PORT_NULL) {
      close(passedFd);
      continue;
    }
    close(passedFd);
    IOSurfaceRef surface = IOSurfaceLookupFromMachPort(port);
    mach_port_deallocate(mach_task_self(), port);
    if (surface == nullptr) continue;
    stashSurface(header.surfaceId, surface);
  }
}

}

bool sendIOSurfaceToViewer(IOSurfaceRef surface, uint32_t surfaceId) {
  if (surface == nullptr || surfaceId == 0) return false;
  const mach_port_t port = IOSurfaceCreateMachPort(surface);
  if (port == MACH_PORT_NULL) return false;
  const int fd = fileport_makefd(port);
  mach_port_deallocate(mach_task_self(), port);
  if (fd < 0) return false;

  const int sock = socket(AF_UNIX, SOCK_DGRAM, 0);
  if (sock < 0) {
    close(fd);
    return false;
  }
  sockaddr_un addr{};
  if (!fillSockaddr(&addr)) {
    close(fd);
    close(sock);
    return false;
  }
  PortHeader header{};
  header.magic = kIOSurfacePortMagic;
  header.surfaceId = surfaceId;
  char cmsgBuf[CMSG_SPACE(sizeof(int))];
  iovec iov{};
  iov.iov_base = &header;
  iov.iov_len = sizeof(header);
  msghdr msg{};
  msg.msg_name = &addr;
  msg.msg_namelen = sizeof(addr);
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = cmsgBuf;
  msg.msg_controllen = sizeof(cmsgBuf);
  cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
  cmsg->cmsg_level = SOL_SOCKET;
  cmsg->cmsg_type = SCM_RIGHTS;
  cmsg->cmsg_len = CMSG_LEN(sizeof(int));
  std::memcpy(CMSG_DATA(cmsg), &fd, sizeof(fd));
  const ssize_t n = sendmsg(sock, &msg, 0);
  close(fd);
  close(sock);
  return n == static_cast<ssize_t>(sizeof(header));
}

void startIOSurfacePortListener() {
  if (gListen.exchange(true)) return;
  unlink(kIOSurfacePortSocketPath);
  const int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
  if (fd < 0) {
    gListen.store(false);
    return;
  }
  sockaddr_un addr{};
  if (!fillSockaddr(&addr) || bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    close(fd);
    gListen.store(false);
    return;
  }
  gListenFd = fd;
  gListenThread = std::thread([fd]() { listenLoop(fd); });
}

void stopIOSurfacePortListener() {
  if (!gListen.exchange(false)) return;
  if (gListenFd >= 0) {
    shutdown(gListenFd, SHUT_RDWR);
    close(gListenFd);
    gListenFd = -1;
  }
  if (gListenThread.joinable()) gListenThread.join();
  unlink(kIOSurfacePortSocketPath);
  std::lock_guard<std::mutex> lock(gMapMutex);
  for (auto& entry : gSurfaces) {
    if (entry.second) CFRelease(entry.second);
  }
  gSurfaces.clear();
}

IOSurfaceRef takeImportedIOSurface(uint32_t surfaceId) {
  if (surfaceId == 0) return nullptr;
  for (int attempt = 0; attempt < 8; ++attempt) {
    {
      std::lock_guard<std::mutex> lock(gMapMutex);
      auto it = gSurfaces.find(surfaceId);
      if (it != gSurfaces.end() && it->second != nullptr) {
        IOSurfaceRef surface = it->second;
        gSurfaces.erase(it);
        return surface;
      }
    }
    IOSurfaceRef lookup = IOSurfaceLookup(surfaceId);
    if (lookup != nullptr) return lookup;
    usleep(8000);
  }
  return IOSurfaceLookup(surfaceId);
}

}

#endif

