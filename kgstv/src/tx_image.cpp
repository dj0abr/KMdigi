#include "transmitter.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace kmkgstv::detail {
namespace {

RgbImage fitImage(const stbi_uc* pixels, int width, int height)
{
    const auto scale = std::max(double(imageWidth) / width, double(imageHeight) / height);
    const auto left = (width - imageWidth / scale) / 2;
    const auto top = (height - imageHeight / scale) / 2;
    RgbImage image;
    const auto sample = [&](int x, int y, int channel) {
        return double(pixels[(std::size_t(y) * width + x) * 3 + channel]);
    };
    for (int y = 0; y < imageHeight; ++y) {
        const auto yy = std::clamp(top + (y + 0.5) / scale - 0.5, 0., double(height - 1));
        const auto y0 = static_cast<int>(yy);
        const auto y1 = std::min(y0 + 1, height - 1);
        for (int x = 0; x < imageWidth; ++x) {
            const auto xx = std::clamp(left + (x + 0.5) / scale - 0.5, 0., double(width - 1));
            const auto x0 = static_cast<int>(xx);
            const auto x1 = std::min(x0 + 1, width - 1);
            for (int channel = 0; channel < 3; ++channel) {
                const auto upper = sample(x0, y0, channel) * (1 - (xx - x0)) +
                                   sample(x1, y0, channel) * (xx - x0);
                const auto lower = sample(x0, y1, channel) * (1 - (xx - x0)) +
                                   sample(x1, y1, channel) * (xx - x0);
                image[(y * imageWidth + x) * 3 + channel] =
                    static_cast<std::uint8_t>(std::lround(upper + (lower - upper) * (yy - y0)));
            }
        }
    }
    return image;
}

} // namespace

RgbImage loadTxImage(const std::filesystem::path& inputPath)
{
    if (!std::filesystem::is_regular_file(inputPath)) {
        throw std::runtime_error("Cannot open image file");
    }
    std::ifstream input(inputPath, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > 64 * 1024 * 1024) {
        throw std::runtime_error("Cannot open image or file size is outside 1 B to 64 MiB");
    }
    std::vector<stbi_uc> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("Cannot read image file");
    }
    int width = 0, height = 0;
    const auto byteCount = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(bytes.data(), byteCount, &width, &height, nullptr) ||
        width <= 0 || height <= 0 || std::int64_t(width) * height > 40'000'000) {
        throw std::runtime_error("Unsupported image format or dimensions (expected PNG, JPEG or BMP)");
    }
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(bytes.data(), byteCount, &width, &height, nullptr, 3), stbi_image_free);
    if (!pixels) {
        throw std::runtime_error("Cannot decode image file");
    }
    return fitImage(pixels.get(), width, height);
}

} // namespace kmkgstv::detail
