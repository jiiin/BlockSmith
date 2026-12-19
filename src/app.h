#pragma once
#include <windows.h>

#include <string>

void AppInit(HWND hwnd, float dpiScale, const std::wstring& openPath);
// Draws one frame. Returns true while something is animating.
bool AppFrame(int width, int height);
bool AppConfirmClose();  // false = user cancelled
void AppDropFile(const std::wstring& path);
void AppShutdown();
