#pragma once

#include <cstdint>
#include <string_view>

namespace kmkgstv {

enum class Mode : std::uint8_t { automatic = 0, msk = 1, fsk4 = 2 };

inline constexpr int imageWidth = 320;
inline constexpr int imageHeight = 240;
inline constexpr int tileSize = 16;
inline constexpr int tileColumns = imageWidth / tileSize;
inline constexpr int tileRows = imageHeight / tileSize;
inline constexpr int tileCount = tileColumns * tileRows;

namespace wire {

inline constexpr int controlPort = 47'129;
inline constexpr int guiPort = 47'125;
inline constexpr char controlPrefix[] = "KMG1 ";
inline constexpr int maxCommandBytes = 65'507;
inline constexpr int maxCallsignBytes = 510;

inline bool validCallsign(std::string_view callsign)
{
    if (callsign.empty() || callsign.size() > maxCallsignBytes) {
        return false;
    }
    for (const unsigned char c : callsign) {
        if (c < '!' || c > '~' || c == '>') {
            return false;
        }
    }
    return true;
}

} // namespace wire
} // namespace kmkgstv
