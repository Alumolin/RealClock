#pragma once

#include "clock_core.h"
#include <atomic>
#include <memory>
#include <string>

namespace realclock {

struct SyncJob {
    std::wstring customHost;
    std::wstring source;
    Anchor sample;
    std::atomic_bool done{false};
};

std::shared_ptr<SyncJob> startQuery(const std::wstring& customHost);

} // namespace realclock
