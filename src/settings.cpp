#include "settings.h"
#include <algorithm>
#include <array>
#include <cwchar>
#include <iterator>

namespace realclock {
namespace {
constexpr auto prefsKey = L"Software\\RealClock\\Preferences";
constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr std::int64_t epochMs = 11644473600000LL;

DWORD number(const wchar_t* path, const wchar_t* name, DWORD fallback) {
    DWORD value{}, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, path, name, RRF_RT_REG_DWORD, nullptr,
                        &value, &size) == ERROR_SUCCESS ? value : fallback;
}
std::wstring readString(HKEY root, const wchar_t* path, const wchar_t* name) {
    DWORD bytes = 0;
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes < sizeof(wchar_t) || bytes > 131072) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS)
        return {};
    value.resize(std::wcslen(value.c_str()));
    return value;
}
std::wstring zoneLabel(const DYNAMIC_TIME_ZONE_INFORMATION& info) {
    std::wstring path = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\";
    path += info.TimeZoneKeyName;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        wchar_t label[512]{};
        const LONG result = RegLoadMUIStringW(key, L"MUI_Display", label, sizeof(label), nullptr, 0, nullptr);
        RegCloseKey(key);
        if (result == ERROR_SUCCESS && label[0]) return label;
    }
    auto label = readString(HKEY_LOCAL_MACHINE, path.c_str(), L"Display");
    if (label.empty()) label = info.StandardName;
    return label.empty() ? info.TimeZoneKeyName : label;
}
FILETIME asFileTime(std::int64_t ms) {
    const auto t = static_cast<ULONGLONG>((ms + epochMs) * 10000);
    return {static_cast<DWORD>(t), static_cast<DWORD>(t >> 32)};
}
bool fromSystemTime(const SYSTEMTIME& time, std::int64_t& ms) {
    FILETIME ft{};
    if (!SystemTimeToFileTime(&time, &ft)) return false;
    const auto value = (ULONGLONG(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    ms = static_cast<std::int64_t>(value / 10000) - epochMs;
    return true;
}
TIME_ZONE_INFORMATION yearRules(const Zone& z, WORD year) {
    TIME_ZONE_INFORMATION rule{};
    auto info=z.info;
    if (!info.DynamicDaylightTimeDisabled && info.TimeZoneKeyName[0] &&
        GetTimeZoneInformationForYear(year,&info,&rule)) return rule;
    rule.Bias=info.Bias;
    rule.StandardBias=info.StandardBias;
    if (!info.DynamicDaylightTimeDisabled) {
        rule.StandardDate=info.StandardDate; rule.DaylightDate=info.DaylightDate;
        rule.DaylightBias=info.DaylightBias;
    }
    return rule;
}
bool digits(const std::wstring& text, size_t from, size_t n, WORD& value) {
    unsigned result = 0;
    for (size_t i = from; i < from + n; ++i) {
        if (text[i] < L'0' || text[i] > L'9') return false;
        result = result * 10 + (text[i] - L'0');
    }
    value = static_cast<WORD>(result);
    return true;
}
} // namespace

Settings loadSettings() {
    Settings s;
    s.overlay = number(prefsKey, L"Overlay", 1) != 0;
    s.seconds = number(prefsKey, L"Seconds", 1) != 0;
    s.theme = static_cast<Theme>(std::min<DWORD>(2, number(prefsKey, L"Theme", 0)));
    s.zoneKey = readString(HKEY_CURRENT_USER, prefsKey, L"Zone");
    s.server = readString(HKEY_CURRENT_USER, prefsKey, L"Server");
    s.customPosition = number(prefsKey, L"CustomPosition", 0) != 0;
    s.position = {static_cast<LONG>(number(prefsKey, L"X", 0)),
                  static_cast<LONG>(number(prefsKey, L"Y", 0))};
    return s;
}
bool saveSettings(const Settings& s) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, prefsKey, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    bool ok = true;
    auto setNumber = [&](const wchar_t* name, DWORD value) {
        if (RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value),
                           sizeof(value)) != ERROR_SUCCESS) ok = false;
    };
    auto setText = [&](const wchar_t* name, const std::wstring& value) {
        if (RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) ok = false;
    };
    setNumber(L"Overlay", s.overlay); setNumber(L"Seconds", s.seconds);
    setNumber(L"Theme", static_cast<DWORD>(s.theme));
    setNumber(L"CustomPosition", s.customPosition);
    setNumber(L"X", s.position.x); setNumber(L"Y", s.position.y);
    setText(L"Zone", s.zoneKey); setText(L"Server", s.server);
    RegCloseKey(key);
    return ok;
}
bool startsAtLogin() { return !readString(HKEY_CURRENT_USER, runKey, L"RealClock").empty(); }
bool setStartAtLogin(bool enable) {
    if (!enable) {
        const LONG err = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"RealClock");
        return err == ERROR_SUCCESS || err == ERROR_FILE_NOT_FOUND;
    }
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return false;
    const auto command = L"\"" + std::wstring(path.data(), length) + L"\"";
    return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"RealClock", REG_SZ, command.c_str(),
                           static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
bool systemDark() {
    return number(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                  L"SystemUsesLightTheme", 1) == 0;
}
std::vector<Zone> enumerateZones() {
    Zone current;
    GetDynamicTimeZoneInformation(&current.info);
    current.label = L"Как в Windows";
    if (current.info.StandardName[0]) current.label += L" — " + std::wstring(current.info.StandardName);
    std::vector<Zone> all{current};
    DYNAMIC_TIME_ZONE_INFORMATION info{};
    for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &info) == ERROR_SUCCESS; ++i) {
        if (!info.TimeZoneKeyName[0]) continue;
        info.DynamicDaylightTimeDisabled = FALSE;
        all.push_back({info.TimeZoneKeyName, zoneLabel(info), info});
    }
    if (std::none_of(all.begin(), all.end(), [](const Zone& z) { return z.key == L"UTC"; }))
        all.push_back({L"UTC", L"(UTC) Всемирное координированное время", {}});
    std::sort(all.begin() + 1, all.end(), [](const Zone& a, const Zone& b) {
        return a.info.Bias != b.info.Bias ? a.info.Bias > b.info.Bias : a.label < b.label;
    });
    return all;
}
bool toLocal(const Zone& z, std::int64_t utcMs, SYSTEMTIME& local) {
    auto ft = asFileTime(utcMs);
    SYSTEMTIME utc{};
    if (!FileTimeToSystemTime(&ft, &utc)) return false;
    using Convert = decltype(&SystemTimeToTzSpecificLocalTimeEx);
    static const auto convert = reinterpret_cast<Convert>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SystemTimeToTzSpecificLocalTimeEx"));
    if (convert) return convert(&z.info,&utc,&local)!=FALSE;
    // Resolve rules for the civil year at the destination, including near New Year.
    const auto approxFt=asFileTime(utcMs-std::int64_t(z.info.Bias)*60000);
    SYSTEMTIME approx{};
    if (!FileTimeToSystemTime(&approxFt,&approx)) return false;
    auto rules=yearRules(z,approx.wYear);
    if (!SystemTimeToTzSpecificLocalTime(&rules,&utc,&local)) return false;
    if (local.wYear==approx.wYear) return true;
    rules=yearRules(z,local.wYear);
    return SystemTimeToTzSpecificLocalTime(&rules,&utc,&local)!=FALSE;
}
bool parseLocal(const Zone& z, const std::wstring& d, const std::wstring& t, std::int64_t& ms) {
    if (d.size() != 10 || d[2] != L'.' || d[5] != L'.' ||
        (t.size() != 5 && t.size() != 8) || t[2] != L':' || (t.size() == 8 && t[5] != L':')) return false;
    SYSTEMTIME local{}, utc{};
    if (!digits(d, 0, 2, local.wDay) || !digits(d, 3, 2, local.wMonth) ||
        !digits(d, 6, 4, local.wYear) || !digits(t, 0, 2, local.wHour) ||
        !digits(t, 3, 2, local.wMinute) || (t.size() == 8 && !digits(t, 6, 2, local.wSecond))) return false;
    if (local.wYear < 2000 || local.wYear > 2135 || local.wHour > 23 ||
        local.wMinute > 59 || local.wSecond > 59) return false;
    using Convert = decltype(&TzSpecificLocalTimeToSystemTimeEx);
    static const auto convert = reinterpret_cast<Convert>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"TzSpecificLocalTimeToSystemTimeEx"));
    if (convert) {
        if (!convert(&z.info,&local,&utc)) return false;
    } else {
        auto rules=yearRules(z,local.wYear);
        if (!TzSpecificLocalTimeToSystemTime(&rules,&local,&utc)) return false;
    }
    if (!fromSystemTime(utc, ms)) return false;
    SYSTEMTIME back{};
    return toLocal(z, ms, back) && local.wYear == back.wYear && local.wMonth == back.wMonth &&
           local.wDay == back.wDay && local.wHour == back.wHour && local.wMinute == back.wMinute &&
           local.wSecond == back.wSecond;
}
std::wstring formatDate(const SYSTEMTIME& t) {
    wchar_t s[24]{};
    swprintf(s, std::size(s), L"%02u.%02u.%04u", unsigned(t.wDay), unsigned(t.wMonth), unsigned(t.wYear));
    return s;
}
std::wstring formatTime(const SYSTEMTIME& t, bool seconds) {
    wchar_t s[24]{};
    swprintf(s, std::size(s), seconds ? L"%02u:%02u:%02u" : L"%02u:%02u",
             unsigned(t.wHour), unsigned(t.wMinute), unsigned(t.wSecond));
    return s;
}
std::wstring utcOffset(const SYSTEMTIME& local, std::int64_t utcMs) {
    std::int64_t wallMs{};
    if (!fromSystemTime(local, wallMs)) return L"UTC";
    const auto minutes = static_cast<int>((wallMs - utcMs) / 60000);
    const int absMinutes = minutes < 0 ? -minutes : minutes;
    wchar_t text[20]{};
    swprintf(text, std::size(text), L"UTC%c%02d:%02d", minutes < 0 ? L'-' : L'+',
             absMinutes / 60, absMinutes % 60);
    return text;
}
} // namespace realclock
