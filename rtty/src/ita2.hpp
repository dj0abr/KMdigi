#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace kmrtty::detail {

constexpr std::uint8_t figuresShift = 27;
constexpr std::uint8_t lettersShift = 31;

class Ita2Encoder {
public:
    std::vector<std::uint8_t> encode(std::string_view text);
    void resetShift() { figures_ = false; }

private:
    bool figures_ = false;
    bool previousCr_ = false;
};

class Ita2Decoder {
public:
    std::optional<char> decode(std::uint8_t code);
    void reset() { figures_ = false; }

private:
    bool figures_ = false;
};

} // namespace kmrtty::detail
