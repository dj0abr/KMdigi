// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace kmmmbake::detail {

using Payload = std::array<std::uint8_t, 219>;

struct ReceivedFrame {
    unsigned type;
    unsigned counter;
    unsigned status;
    Payload payload;
};

std::uint16_t crc16(const std::uint8_t* data, std::size_t size);

class FrameDecoder {
public:
    FrameDecoder();
    std::optional<ReceivedFrame> push(std::uint8_t symbol);
    void reset() noexcept { next_ = filled_ = 0; }

private:
    static constexpr unsigned frameSymbols = 258 * 8 / 3;
    static constexpr unsigned syncSymbols = 8;
    std::array<std::uint8_t, frameSymbols> symbols_{};
    std::array<std::array<std::uint8_t, syncSymbols>, 7> headers_{};
    std::array<std::array<std::uint8_t, 8>, 7> inverse_{};
    unsigned next_ = 0;
    unsigned filled_ = 0;
};

} // namespace kmmmbake::detail
