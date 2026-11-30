#pragma once

namespace kmrtty::wire {

inline constexpr int controlPort = 47'122;
inline constexpr int guiPort = 47'123;
inline constexpr int maxTextBytes = 512;
inline constexpr char controlPrefix[] = "KMR1 ";
inline constexpr char textPrefix[] = "KMR1 TEXT ";

} // namespace kmrtty::wire
