// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace kmmmbake::wire {

inline constexpr int controlPort = 47'135;
inline constexpr int guiPort = 47'136;
inline constexpr char controlPrefix[] = "KMM1 ";
inline constexpr char textPrefix[] = "KMM1 TEXT ";
inline constexpr char cwSkimmer[] = "CW_SKIMMER";
inline constexpr char dxCluster[] = "DX_CLUSTER";
inline constexpr char bulletin[] = "BULLETIN";
inline constexpr int maxCommandBytes = 512;
inline constexpr int maxDatagramBytes = 8'192;
inline constexpr int bulletinPartBytes = maxDatagramBytes - 128;
inline constexpr int maxBulletinTextBytes = 16 * 1024 * 1024;
inline constexpr int maxBulletinParts = (maxBulletinTextBytes + bulletinPartBytes - 1) / bulletinPartBytes;

inline constexpr char constellationMagic[] = "KMMI";
inline constexpr int constellationHeaderBytes = 9;
inline constexpr int constellationPointBytes = 4;
inline constexpr int maxConstellationPoints = 96;
inline constexpr int constellationScale = 4096;

} // namespace kmmmbake::wire
