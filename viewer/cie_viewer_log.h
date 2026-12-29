#pragma once

#include <string>

std::string viewerLogPath();
std::string viewerExecutableDir();
bool viewerDebugLogEnabled();
void logViewerEvent(const std::string& msg);
bool viewerDiagnosticsEnabled();
bool viewerEnvFlagEnabled(const char* name, bool defaultValue);
bool viewerCudaDisabled();
void logViewerDiagnostic(bool enabled, const std::string& msg);

