#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>

#include <mutex>
#include <string>

#include "CIE_plotMetal.h"
#include "cie_plot_iosurface_share.h"

#define GLFW_EXPOSE_NATIVE_COCOA
#define GLFW_EXPOSE_NATIVE_NSGL
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

namespace CIE_plotMetal {
namespace detail {

struct MetalContext {
  id<MTLDevice> device = nil;
  id<MTLCommandQueue> queue = nil;
  std::string deviceName;
  std::string initError;
  bool ready = false;
};

MetalContext& metalContext() {
  static MetalContext ctx;
  return ctx;
}

bool ensureContext(std::string* error) {
  static std::once_flag once;
  MetalContext& ctx = metalContext();
  std::call_once(once, []() {
    @autoreleasepool {
      MetalContext& c = metalContext();
      c.device = MTLCreateSystemDefaultDevice();
      if (c.device == nil) {
        c.initError = "No Metal device available.";
        return;
      }
      c.deviceName = [[c.device name] UTF8String] ?: "";
      c.queue = [c.device newCommandQueue];
      if (c.queue == nil) {
        c.initError = "Failed to create Metal command queue.";
        return;
      }
      c.ready = true;
    }
  });
  if (!ctx.ready && error) *error = ctx.initError;
  return ctx.ready;
}

}

void* nativeGlContextFromGlfwWindow(void* glfwWindow) {
  if (glfwWindow == nullptr) return nullptr;
  return glfwGetNSGLContext(static_cast<GLFWwindow*>(glfwWindow));
}

bool activateWindow(void* nativeWindow) {
  if (nativeWindow == nullptr) return false;
  @autoreleasepool {
    NSWindow* window = (__bridge NSWindow*)nativeWindow;
    if (window == nil) return false;
    [NSApp activateIgnoringOtherApps:YES];
    [window orderFrontRegardless];
    [window makeKeyAndOrderFront:nil];
    return [NSApp isActive] && [window isKeyWindow];
  }
}

uint32_t currentModifierFlags() {
  @autoreleasepool {
    const NSEventModifierFlags flags = [NSEvent modifierFlags];
    uint32_t out = 0;
    if ((flags & NSEventModifierFlagShift) != 0) out |= ModifierFlagShift;
    if ((flags & NSEventModifierFlagControl) != 0) out |= ModifierFlagControl;
    if ((flags & NSEventModifierFlagOption) != 0) out |= ModifierFlagAlt;
    if ((flags & NSEventModifierFlagCommand) != 0) out |= ModifierFlagSuper;
    return out;
  }
}

ProbeResult probe() {
  ProbeResult result{};
  std::string error;
  result.available = detail::ensureContext(&error);
  detail::MetalContext& ctx = detail::metalContext();
  result.queueReady = (ctx.queue != nil);
  result.deviceName = ctx.deviceName.c_str();
  CiePlotResident::startIOSurfacePortListener();
  return result;
}

}
