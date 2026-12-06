#include "win_common.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include "network.h"

namespace realclock {
namespace {

bool queryHost(const wchar_t* host, Anchor& sample) {
    ADDRINFOW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    ADDRINFOW* raw = nullptr;
    if (GetAddrInfoW(host, L"123", &hints, &raw) != 0) return false;
    std::unique_ptr<ADDRINFOW, decltype(&FreeAddrInfoW)> addresses(raw, FreeAddrInfoW);

    const auto deadline = GetTickCount64() + 4200;
    for (auto* addr = raw; addr && GetTickCount64() < deadline; addr = addr->ai_next) {
        SOCKET sock = socket(addr->ai_family, SOCK_DGRAM, IPPROTO_UDP);
        if (sock == INVALID_SOCKET) continue;
        // A connected UDP socket accepts replies from this address and port only.
        const DWORD timeout = 1400;
        bool ok = setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                             reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0;
        ok = ok && connect(sock, addr->ai_addr, static_cast<int>(addr->ai_addrlen)) == 0;
        Cookie cookie{};
        ok = ok && BCryptGenRandom(nullptr, cookie.data(), static_cast<ULONG>(cookie.size()),
                                   BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
        if (ok) {
            std::array<std::uint8_t, 48> request{};
            request[0] = 0x23; // NTPv4, client mode. The transmit field is an echoed nonce.
            request[2] = 10;
            std::copy(cookie.begin(), cookie.end(), request.begin() + 40);
            const auto sent = GetTickCount64();
            ok = send(sock, reinterpret_cast<const char*>(request.data()),
                      static_cast<int>(request.size()), 0) == static_cast<int>(request.size());
            if (ok) {
                std::array<std::uint8_t, 1024> reply{};
                const int n = recv(sock, reinterpret_cast<char*>(reply.data()),
                                   static_cast<int>(reply.size()), 0);
                const auto arrived = GetTickCount64();
                ok = n >= 48 && decodeReply(reply.data(), static_cast<std::size_t>(n),
                                            cookie, sent, arrived, sample);
            }
        }
        closesocket(sock);
        if (ok) return true;
    }
    return false;
}

void CALLBACK runQuery(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<std::shared_ptr<SyncJob>> owner(static_cast<std::shared_ptr<SyncJob>*>(context));
    SyncJob& job = **owner;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) == 0) {
        if (!job.customHost.empty()) {
            if (queryHost(job.customHost.c_str(), job.sample)) job.source = job.customHost;
        } else {
            for (const wchar_t* host : {L"time.cloudflare.com", L"time.windows.com"}) {
                if (queryHost(host, job.sample)) { job.source = host; break; }
            }
        }
        WSACleanup();
    }
    job.done.store(true, std::memory_order_release);
}
} // namespace

std::shared_ptr<SyncJob> startQuery(const std::wstring& customHost) {
    auto job = std::make_shared<SyncJob>();
    job->customHost = customHost;
    auto owner = std::make_unique<std::shared_ptr<SyncJob>>(job);
    if (TrySubmitThreadpoolCallback(runQuery, owner.get(), nullptr)) owner.release();
    else job->done.store(true, std::memory_order_release);
    return job;
}
} // namespace realclock
