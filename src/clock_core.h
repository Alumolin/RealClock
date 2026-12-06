#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace realclock {

// UTC at the instant of a monotonic timer reading. No civil clock is consulted.
struct Anchor {
    std::int64_t utcMs = 0;
    std::uint64_t tickMs = 0;
    bool valid = false;

    std::int64_t at(std::uint64_t tick) const {
        return utcMs + static_cast<std::int64_t>(tick - tickMs);
    }
};

using Cookie = std::array<std::uint8_t, 8>;

inline std::uint32_t readBig32(const std::uint8_t* data) {
    return (std::uint32_t(data[0]) << 24) | (std::uint32_t(data[1]) << 16) |
           (std::uint32_t(data[2]) << 8) | data[3];
}

inline std::int64_t ntpToUnixMs(const std::uint8_t* field) {
    // Resolve the NTP rollover in 2036 without asking for the PC's year.
    // Map the 32-bit field to the era window beginning on 2000-01-01.
    constexpr std::int64_t ntpAtUnixEpoch = 2208988800LL;
    constexpr std::int64_t ntpAtYear2000 = 3155673600LL;
    std::int64_t seconds = readBig32(field);
    if (seconds < ntpAtYear2000) seconds += (1LL << 32);
    const auto fractionalMs = (std::uint64_t(readBig32(field + 4)) * 1000) >> 32;
    return (seconds - ntpAtUnixEpoch) * 1000 + std::int64_t(fractionalMs);
}

inline bool decodeReply(const std::uint8_t* packet, std::size_t size,
                        const Cookie& cookie, std::uint64_t sent,
                        std::uint64_t arrived, Anchor& out) {
    if (size < 48 || arrived < sent || arrived - sent > 4000) return false;
    const unsigned version = (packet[0] >> 3) & 7;
    if ((packet[0] & 7) != 4 || (version != 3 && version != 4) ||
        (packet[0] >> 6) == 3 || packet[1] == 0 || packet[1] > 15) return false;
    if (!std::equal(cookie.begin(), cookie.end(), packet + 24)) return false;

    const Cookie zero{};
    if (std::equal(zero.begin(), zero.end(), packet + 32) ||
        std::equal(zero.begin(), zero.end(), packet + 40)) return false;
    const auto receivedUtc = ntpToUnixMs(packet + 32);
    const auto sentUtc = ntpToUnixMs(packet + 40);
    const auto processing = sentUtc - receivedUtc;
    const auto rtt = static_cast<std::int64_t>(arrived - sent);
    // Allow for the resolution of GetTickCount64 (usually 10–16 ms).
    if (processing < 0 || processing > rtt + 32) return false;
    out = {sentUtc + std::max<std::int64_t>(0, rtt - processing) / 2, arrived, true};
    return true;
}

} // namespace realclock
