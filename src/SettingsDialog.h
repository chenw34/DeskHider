#pragma once

#include <windows.h>

#include "Config.h"

// 打开模态设置窗口；点击“确定”且校验通过时返回 true，并把结果写入 result。
bool ShowSettingsDialog(HINSTANCE hInst, HWND owner, const AppConfig& current, AppConfig& result);
