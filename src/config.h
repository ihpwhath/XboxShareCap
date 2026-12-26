#pragma once

#include "common.h"

namespace Config {

AppConfig Load();
bool Save(const AppConfig& cfg, bool syncAutoStart = true);

bool IsAutoStartEnabled();
bool SetAutoStartEnabled(bool enable);

std::wstring GetConfigFilePath();

} // namespace Config
