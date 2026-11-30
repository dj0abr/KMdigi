// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace kmwaterfalltext::wire {

inline constexpr int controlPort = 47'130;
inline constexpr int guiPort = 47'131;
inline constexpr char controlPrefix[] = "KMW1 ";
inline constexpr int maxCommandBytes = 512;
inline constexpr int maxTextBytes = 24;
inline constexpr unsigned minRowMs = 100;
inline constexpr unsigned maxRowMs = 400;
inline constexpr unsigned rowStepMs = 20;
inline constexpr unsigned defaultRowMs = 100;
inline constexpr unsigned defaultLevel = 100;

} // namespace kmwaterfalltext::wire
