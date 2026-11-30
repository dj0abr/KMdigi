#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kmaudio::detail {

struct CaptureGain {
    int percent;
    std::string device;
};

// Empty device name means the system default. An unset percent only reads the mixer.
CaptureGain systemCaptureGain(const std::string& device, std::int64_t process,
                              std::optional<int> percent = std::nullopt);

} // namespace kmaudio::detail
