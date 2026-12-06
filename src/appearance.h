#pragma once
#include "settings.h"
#include <string>

namespace realclock {
struct Colors {
    bool dark;
    COLORREF bg, text, muted, accent, warning, field;
};
Colors palette(Theme theme);
void paintClock(HWND window, HDC dc, const Colors& colors, const std::wstring& time,
                const std::wstring& detail, bool warning);
void placeClock(HWND window, const Settings& settings);
bool anchorCovered(HWND window);
} // namespace realclock
