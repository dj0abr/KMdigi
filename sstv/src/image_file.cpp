#include "image_file.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace kmsstv::detail {
namespace {

constexpr auto maxFileBytes = 64 * 1024 * 1024;
constexpr auto maxPixels = 40'000'000;

struct Axis {
    int low;
    int high;
    double blend;
};

Axis interpolation(int index, int targetSize, int sourceSize)
{
    const auto pos = std::clamp((index + 0.5) * sourceSize / targetSize - 0.5,
                                0.0, double(sourceSize - 1));
    const auto low = static_cast<int>(pos);
    return {low, std::min(low + 1, sourceSize - 1), pos - low};
}

double blend(double from, double to, double amount)
{
    return from + (to - from) * amount;
}

} // namespace

std::unique_ptr<qo100::sstv::Image> loadImage(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > maxFileBytes) {
        throw std::runtime_error("Cannot open image or file size is outside 1 B to 64 MiB");
    }
    std::vector<stbi_uc> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("Cannot read image file");
    }

    int sourceWidth = 0;
    int sourceHeight = 0;
    const auto byteCount = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(bytes.data(), byteCount, &sourceWidth, &sourceHeight, nullptr) ||
        sourceWidth <= 0 || sourceHeight <= 0 ||
        std::int64_t(sourceWidth) * sourceHeight > maxPixels) {
        throw std::runtime_error("Unsupported image format or dimensions");
    }
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(bytes.data(), byteCount, &sourceWidth, &sourceHeight, nullptr, 4),
        stbi_image_free);
    if (!pixels) {
        throw std::runtime_error("Cannot decode image file");
    }

    constexpr int width = qo100::sstv::width;
    constexpr int height = qo100::sstv::height;
    const auto scale = std::min(double(width) / sourceWidth, double(height) / sourceHeight);
    const auto targetWidth = std::clamp(static_cast<int>(std::lround(sourceWidth * scale)), 1, width);
    const auto targetHeight = std::clamp(static_cast<int>(std::lround(sourceHeight * scale)), 1, height);
    const auto left = (width - targetWidth) / 2;
    const auto top = (height - targetHeight) / 2;
    const auto sample = [&](int x, int y, int channel) {
        const auto* pixel = pixels.get() + (std::size_t(y) * sourceWidth + x) * 4;
        return blend(255, pixel[channel], pixel[3] / 255.0);
    };

    auto image = std::make_unique<qo100::sstv::Image>();
    for (auto& row : *image) {
        row.fill(255);
    }
    for (int y = 0; y < targetHeight; ++y) {
        const auto yy = interpolation(y, targetHeight, sourceHeight);
        for (int x = 0; x < targetWidth; ++x) {
            const auto xx = interpolation(x, targetWidth, sourceWidth);
            for (int channel = 0; channel < 3; ++channel) {
                const auto first = blend(sample(xx.low, yy.low, channel),
                                         sample(xx.high, yy.low, channel), xx.blend);
                const auto second = blend(sample(xx.low, yy.high, channel),
                                          sample(xx.high, yy.high, channel), xx.blend);
                (*image)[top + y][3 * (left + x) + channel] =
                    static_cast<std::uint8_t>(std::lround(blend(first, second, yy.blend)));
            }
        }
    }
    return image;
}

} // namespace kmsstv::detail
