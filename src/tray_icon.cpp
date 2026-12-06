#include "tray_icon.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace realclock {
// Monochrome pixel digits stay distinct even at the tray's smallest size (16 px).
HICON makeTrayIcon(int side, int hour, int minute, bool dark, bool offline) {
    static const unsigned char digits[11][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
        {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},
        {0,0,7,0,0}
    };
    side = std::clamp(side, 16, 128);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = side; info.bmiHeader.biHeight = -side;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    HBITMAP color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!color || !data) { if (color) DeleteObject(color); return nullptr; }
    auto* pixels = static_cast<std::uint32_t*>(data);
    const std::uint32_t fg = dark ? 0xfff3f7fa : 0xff152932;
    const std::uint32_t lower = offline ? (dark ? 0xffffca7c : 0xff7a4900)
                                        : (dark ? 0xff80e3d4 : 0xff075b5b);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const int u = x * 16 / side, v = y * 16 / side;
            const int line = v < 8 ? hour : minute;
            const int row = v - (v < 8 ? 1 : 9);
            const int column = u < 8 ? u - 1 : u - 9;
            const int digit = line < 0 ? 10 : (u < 8 ? line / 10 : line % 10);
            auto p = dark ? 0xff20292fU : 0xffe8f2f3U;
            if (row >= 0 && row < 5 && column >= 0 && column < 6 &&
                (digits[digit][row] & (4 >> (column / 2)))) p = v < 8 ? fg : lower;
            if ((u == 0 || u == 15) && (v == 0 || v == 15)) p = 0;
            pixels[y * side + x] = p;
        }
    }
    const std::vector<BYTE> zeroMask(((side + 15) / 16) * 2 * side, 0);
    HBITMAP mask = CreateBitmap(side, side, 1, 1, zeroMask.data());
    ICONINFO iconInfo{};
    iconInfo.fIcon = TRUE; iconInfo.hbmColor = color; iconInfo.hbmMask = mask;
    HICON icon = mask ? CreateIconIndirect(&iconInfo) : nullptr;
    if (mask) DeleteObject(mask);
    DeleteObject(color);
    return icon;
}
}
