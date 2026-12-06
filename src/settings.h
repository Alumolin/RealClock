#pragma once
#include "win_common.h"
#include <cstdint>
#include <string>
#include <vector>

namespace realclock {
enum class Theme { System, Dark, Light };

struct Settings {
    bool overlay = true;
    bool seconds = true;
    Theme theme = Theme::System;
    std::wstring zoneKey;
    std::wstring server;
    bool customPosition = false;
    POINT position{};
};

struct Zone {
    std::wstring key, label;
    DYNAMIC_TIME_ZONE_INFORMATION info{};
};

Settings loadSettings();
bool saveSettings(const Settings& value);
bool startsAtLogin();
bool setStartAtLogin(bool enable);
bool systemDark();
std::vector<Zone> enumerateZones();
bool toLocal(const Zone& zone, std::int64_t utcMs, SYSTEMTIME& local);
bool parseLocal(const Zone& zone, const std::wstring& date, const std::wstring& time,
                std::int64_t& utcMs);
std::wstring formatDate(const SYSTEMTIME& t);
std::wstring formatTime(const SYSTEMTIME& t, bool seconds);
std::wstring utcOffset(const SYSTEMTIME& local, std::int64_t utcMs);
} // namespace realclock
