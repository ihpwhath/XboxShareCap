#pragma once

#include "common.h"

namespace Config {

std::wstring GetDefaultPicturesDir();
std::wstring GetConfigFilePath();
AppConfig    Load();
bool         Save(const AppConfig& cfg);

// Windows login auto-start (HKCU\Software\Microsoft\Windows\CurrentVersion\Run)
bool         IsAutoStartEnabled();
bool         SetAutoStartEnabled(bool enable);

// Ensure target directory exists
bool         EnsureDirectoryExists(const std::wstring& dir);

} // namespace Config
