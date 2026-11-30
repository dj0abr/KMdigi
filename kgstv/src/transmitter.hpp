#pragma once

#include <KMkgstv/KgstvProtocol.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <string_view>
#include <vector>

namespace kmkgstv::detail {

using RgbImage = std::array<std::uint8_t, imageWidth * imageHeight * 3>;

using Pcm = std::vector<std::uint8_t>;

RgbImage loadTxImage(const std::filesystem::path& path);
Pcm encodeImagePcm(const RgbImage& image, std::string_view callsign,
                   const std::function<bool()>& canceled,
                   Mode mode, bool convolution, double amplitude);

void writeImageWav(const RgbImage& image, std::string_view callsign,
                   const std::filesystem::path& outputPath,
                   Mode mode = Mode::msk, bool convolution = false);

} // namespace kmkgstv::detail
