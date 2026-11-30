#pragma once

#include <cstdint>

namespace kmsstv {

// Numeric values are the seven SSTV VIS bits, without parity.
enum class Mode : std::uint8_t { martin1 = 44, martin2 = 40, scottie1 = 60, scottie2 = 56 };

inline constexpr int imageWidth = 320;
inline constexpr int imageHeight = 256;

namespace wire {

inline constexpr int controlPort = 47'128;
inline constexpr int guiPort = 47'124;
inline constexpr char controlPrefix[] = "KMS1 ";
inline constexpr int maxCommandBytes = 65'507;

} // namespace wire
} // namespace kmsstv
