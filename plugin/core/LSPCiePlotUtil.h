#pragma once

#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace LSPCiePlot {

std::string parentDir(const std::string& path);
std::string filenameOnly(const std::string& path);
std::string joinPath(const std::string& a, const std::string& b);
bool isAbsolutePath(const std::string& p);
bool fileExistsForLaunch(const std::string& p);
std::string findBundleRootFromModule(const std::string& modulePath);
std::string pluginModulePath();
bool cubeViewerDebugEnabled();
void cubeViewerDebugLog(const std::string& msg);

#if defined(_WIN32)
HANDLE openViewerPipeHandle(const std::string& pipe);
#endif

uint64_t fnv1a64(const std::string& s);
void wakePluginControlSocket(const std::string& path, const std::string& line);
std::string jsonEscape(const std::string& s);
bool extractJsonStringField(const std::string& json, const std::string& key, std::string* out);
std::string cubeViewerPipeName();
std::string viewerExecutableName();
void openUrl(const std::string& url);

#if defined(_WIN32)
bool launchPathWithShell(const std::string& path);
#else
bool spawnDetached(const std::vector<std::string>& args);
#endif

void openLogExternally();

}

