#include "tile.hpp"
#include "jpeg_tables.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kmkgstv::detail {
namespace {

using Block = std::array<double, 64>;
constexpr std::array<double, 16> scales{
    .07, .08, .09, .10, .20, .30, .40, .50, .60, .80, 1., 1.2, 1.4, 1.6, 1.8, 2.
};

class BitReader {
public:
    explicit BitReader(const Bits& bits) : bits_(bits) {}

    int read(int width)
    {
        if (position_ + width > bits_.size()) {
            return -1;
        }
        int value = 0;
        for (int i = 0; i < width; ++i) {
            value = (value << 1) | bits_[position_++];
        }
        return value;
    }

    bool empty() const { return position_ == bits_.size(); }

    bool amplitude(int width, double& value)
    {
        const auto bits = read(width);
        if (bits < 0) {
            return false;
        }
        value = bits;
        if (width != 0 && bits < (1 << (width - 1))) {
            value = -(bits + (1 << (width - 1)));
        }
        return true;
    }

private:
    const Bits& bits_;
    std::size_t position_ = 0;
};

struct HuffmanCode {
    const std::array<std::uint8_t, 16>& counts;
    const std::uint8_t* symbols;

    int read(BitReader& bits) const
    {
        int code = 0, lowest = 0, offset = 0;
        for (int count : counts) {
            const auto bit = bits.read(1);
            if (bit < 0) {
                return -1;
            }
            code = (code << 1) | bit;
            const auto index = code - lowest;
            if (index >= 0 && index < count) {
                return symbols[offset + index];
            }
            offset += count;
            lowest = (lowest + count) << 1;
        }
        return -1;
    }

    void write(Bits& bits, int symbol) const
    {
        unsigned code = 0;
        int width = 0;
        const auto* next = symbols;
        for (int count : counts) {
            ++width;
            const auto* end = next + count;
            const auto* match = std::find(next, end, symbol);
            if (match != end) {
                appendBits(bits, code + static_cast<unsigned>(match - next), width);
                return;
            }
            code = (code + count) << 1;
            next = end;
        }
        throw std::runtime_error("KG-STV coefficient is outside the Huffman table");
    }
};

constexpr HuffmanCode lumaDc{jpeg::lumaDcCounts, jpeg::lumaDcSymbols.data()};
constexpr HuffmanCode chromaDc{jpeg::chromaDcCounts, jpeg::chromaDcSymbols.data()};
constexpr HuffmanCode lumaAc{jpeg::lumaAcCounts, jpeg::lumaAcSymbols.data()};
constexpr HuffmanCode chromaAc{jpeg::chromaAcCounts, jpeg::chromaAcSymbols.data()};

using DctBasis = std::array<std::array<double, 8>, 8>;

const DctBasis& dctBasis()
{
    static const auto basis = [] {
        constexpr double pi = 3.14159265358979323846;
        DctBasis result{};
        for (int pixel = 0; pixel < 8; ++pixel) {
            result[pixel][0] = 0.5 / std::sqrt(2.0);
            for (int freq = 1; freq < 8; ++freq) {
                result[pixel][freq] = 0.5 * std::cos(pi * (2 * pixel + 1) * freq / 16);
            }
        }
        return result;
    }();
    return basis;
}

Block inverseDct(const Block& coefficients)
{
    const auto& basis = dctBasis();
    Block horizontal{}, pixels{};
    for (int row = 0; row < 8; ++row) {
        for (int x = 0; x < 8; ++x) {
            for (int u = 0; u < 8; ++u) {
                horizontal[row * 8 + x] += coefficients[row * 8 + u] * basis[x][u];
            }
        }
    }
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            for (int v = 0; v < 8; ++v) {
                pixels[y * 8 + x] += horizontal[v * 8 + x] * basis[y][v];
            }
        }
    }
    return pixels;
}

Block forwardDct(const Block& pixels)
{
    const auto& basis = dctBasis();
    Block horizontal{}, coefficients{};
    for (int row = 0; row < 8; ++row) {
        for (int u = 0; u < 8; ++u) {
            for (int x = 0; x < 8; ++x) {
                horizontal[row * 8 + u] += pixels[row * 8 + x] * basis[x][u];
            }
        }
    }
    for (int v = 0; v < 8; ++v) {
        for (int u = 0; u < 8; ++u) {
            for (int y = 0; y < 8; ++y) {
                coefficients[v * 8 + u] += horizontal[y * 8 + u] * basis[y][v];
            }
        }
    }
    return coefficients;
}

bool readBlock(BitReader& reader, double scale, bool chroma, Block& output)
{
    Block coefficients{};
    const auto& dc = chroma ? chromaDc : lumaDc;
    const auto& ac = chroma ? chromaAc : lumaAc;
    const int dcWidth = dc.read(reader);
    if (dcWidth < 0 || dcWidth > 11 || !reader.amplitude(dcWidth, coefficients[0])) {
        return false;
    }
    for (unsigned position = 1; position < coefficients.size();) {
        const int symbol = ac.read(reader);
        if (symbol < 0) {
            return false;
        }
        if (symbol == 0) {
            break;
        }
        if (symbol == 0xf0) {
            position += 16;
            if (position > coefficients.size()) {
                return false;
            }
            continue;
        }
        position += static_cast<unsigned>(symbol >> 4);
        const int width = symbol & 15;
        if (position >= coefficients.size() || width == 0 || width > 10 ||
            !reader.amplitude(width, coefficients[jpeg::zigzag[position]])) {
            return false;
        }
        ++position;
    }
    const auto& quantization = chroma ? jpeg::chromaQuantization : jpeg::lumaQuantization;
    for (std::size_t i = 0; i < coefficients.size(); ++i) {
        coefficients[i] *= quantization[i] * scale;
    }
    output = inverseDct(coefficients);
    return true;
}

void writeCoefficient(Bits& bits, const HuffmanCode& code, int value, int zeroRun = 0)
{
    const auto magnitude = std::abs(value);
    int width = 0;
    for (auto remaining = magnitude; remaining != 0; remaining >>= 1) {
        ++width;
    }
    code.write(bits, (zeroRun << 4) | width);
    if (width != 0) {
        // In KG-STV the top bit is clear for a negative coefficient.
        appendBits(bits, value < 0 ? magnitude - (1 << (width - 1)) : magnitude, width);
    }
}

void writeBlock(Bits& bits, const Block& pixels, double scale, bool chroma)
{
    const auto coefficients = forwardDct(pixels);
    const auto& quantization = chroma ? jpeg::chromaQuantization : jpeg::lumaQuantization;
    const auto& dc = chroma ? chromaDc : lumaDc;
    const auto& ac = chroma ? chromaAc : lumaAc;
    const auto quantize = [&](std::size_t i) {
        return static_cast<int>(std::lround(coefficients[i] / (quantization[i] * scale)));
    };

    writeCoefficient(bits, dc, quantize(0));
    int zeroRun = 0;
    for (std::size_t i = 1; i < jpeg::zigzag.size(); ++i) {
        const auto value = quantize(jpeg::zigzag[i]);
        if (value == 0) {
            ++zeroRun;
            continue;
        }
        while (zeroRun >= 16) {
            ac.write(bits, 0xf0);
            zeroRun -= 16;
        }
        writeCoefficient(bits, ac, value, zeroRun);
        zeroRun = 0;
    }
    if (zeroRun != 0) {
        ac.write(bits, 0);
    }
}

std::uint8_t channel(double value)
{
    // Prevent inverse-DCT roundoff from lowering exact integer channel values.
    return static_cast<std::uint8_t>(std::clamp(value + 1.e-9, 0., 255.));
}

} // namespace

bool decodeTile(const Bits& bits, int scale, std::array<std::uint8_t, imageTileBytes>& rgb)
{
    if (scale < 0 || scale >= static_cast<int>(scales.size())) {
        return false;
    }

    BitReader reader(bits);
    std::array<Block, 6> planes{};
    for (std::size_t block = 0; block < planes.size(); ++block) {
        if (!readBlock(reader, scales[scale], block >= 4, planes[block])) {
            return false;
        }
    }
    if (!reader.empty()) {
        return false;
    }

    for (int y = 0; y < tileSize; ++y) {
        for (int x = 0; x < tileSize; ++x) {
            const auto pixel = (y * tileSize + x) * 3;
            const auto luma = planes[(y / 8) * 2 + x / 8][(y % 8) * 8 + x % 8] + 128.;
            const auto cb = planes[4][(y / 2) * 8 + x / 2];
            const auto cr = planes[5][(y / 2) * 8 + x / 2];
            // KG-STV's luma/chroma transform uses the BGR component order.
            rgb[pixel] = channel(luma + 1.772 * cb);
            rgb[pixel + 1] = channel(luma - 0.344136 * cb - 0.714136 * cr);
            rgb[pixel + 2] = channel(luma + 1.402 * cr);
        }
    }
    return true;
}

Bits encodeTile(const std::array<std::uint8_t, imageTileBytes>& rgb, int scale)
{
    const auto factor = scales.at(scale);
    std::array<Block, 6> planes{};
    for (int y = 0; y < tileSize; ++y) {
        for (int x = 0; x < tileSize; ++x) {
            const auto pixel = (y * tileSize + x) * 3;
            const double r = rgb[pixel], g = rgb[pixel + 1], b = rgb[pixel + 2];
            // Center Y at 128 and average each 2x2 group of centered chroma samples.
            planes[(y / 8) * 2 + x / 8][(y % 8) * 8 + x % 8] = 0.114*r + 0.587*g + 0.299*b - 128;
            const auto chroma = (y / 2) * 8 + x / 2;
            planes[4][chroma] += (0.5*r - 0.331264*g - 0.168736*b) / 4;
            planes[5][chroma] += (-0.081312*r - 0.418688*g + 0.5*b) / 4;
        }
    }
    Bits bits;
    for (std::size_t block = 0; block < planes.size(); ++block) {
        writeBlock(bits, planes[block], factor, block >= 4);
    }
    if (bits.size() > maxPayloadSize) {
        throw std::runtime_error("KG-STV tile exceeds 4095 payload bits");
    }
    return bits;
}

} // namespace kmkgstv::detail
