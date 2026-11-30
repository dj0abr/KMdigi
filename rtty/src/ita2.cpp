#include "ita2.hpp"

#include <algorithm>
#include <array>
#include <string>

namespace kmrtty::detail {
namespace {

// ITU-T S.1, with unused and non-printing combinations mapped to zero.
constexpr std::array<char, 32> letters{
    0, 'E', '\n', 'A', ' ', 'S', 'I', 'U',
    '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
    'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q',
    'O', 'B', 'G', 0, 'M', 'X', 'V', 0
};

constexpr std::array<char, 32> figures{
    0, '3', '\n', '-', ' ', '\'', '8', '7',
    '\r', 0, '4', 0, ',', 0, ':', '(',
    '5', '+', ')', '2', 0, '6', '0', '1',
    '9', '?', 0, 0, '.', '/', '=', 0
};

std::string normalize(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i++]);
        if (byte < 128) {
            if (byte == '\t') {
                result += ' ';
            } else if (byte == '\r' || byte == '\n' || byte >= ' ') {
                result += static_cast<char>(byte >= 'a' && byte <= 'z' ? byte - 'a' + 'A' : byte);
            }
            continue;
        }

        const auto first = i - 1;
        while (i < text.size() && (static_cast<unsigned char>(text[i]) & 0xc0) == 0x80) {
            ++i;
        }
        const auto character = text.substr(first, i - first);
        if (character == u8"Ä" || character == u8"ä") {
            result += "AE";
        } else if (character == u8"Ö" || character == u8"ö") {
            result += "OE";
        } else if (character == u8"Ü" || character == u8"ü") {
            result += "UE";
        } else if (character == u8"ß" || character == u8"ẞ") {
            result += "SS";
        } else {
            result += '?';
        }
    }
    return result;
}

} // namespace

std::vector<std::uint8_t> Ita2Encoder::encode(std::string_view text)
{
    std::vector<std::uint8_t> codes;
    for (const char ch : normalize(text)) {
        if (ch == '\n' && !previousCr_) {
            codes.push_back(8);
        }
        previousCr_ = ch == '\r';

        const auto& current = figures_ ? figures : letters;
        const auto code = std::find(current.begin(), current.end(), ch);
        if (code != current.end()) {
            codes.push_back(static_cast<std::uint8_t>(code - current.begin()));
            continue;
        }

        const auto& alternate = figures_ ? letters : figures;
        const auto alternateCode = std::find(alternate.begin(), alternate.end(), ch);
        if (alternateCode != alternate.end()) {
            figures_ = !figures_;
            codes.push_back(figures_ ? figuresShift : lettersShift);
            codes.push_back(static_cast<std::uint8_t>(alternateCode - alternate.begin()));
            continue;
        }

        if (!figures_) {
            figures_ = true;
            codes.push_back(figuresShift);
        }
        codes.push_back(25); // question mark
    }
    return codes;
}

std::optional<char> Ita2Decoder::decode(std::uint8_t code)
{
    if (code == lettersShift || code == figuresShift) {
        figures_ = code == figuresShift;
        return std::nullopt;
    }
    const auto text = (figures_ ? figures : letters)[code];
    return text != 0 ? std::optional<char>{text} : std::nullopt;
}

} // namespace kmrtty::detail
