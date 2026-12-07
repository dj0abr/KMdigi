#include "wave_file.hpp"

#include <KMaudio/AudioProtocol.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace kmaudio::detail {
namespace {

constexpr std::uint16_t pcmFormat = 1;
constexpr std::uint16_t channels = 1;
constexpr std::uint16_t sampleBytes = 2;
constexpr std::uint32_t headerBytes = 44;
constexpr std::uint32_t riffOverhead = headerBytes - 8;
constexpr std::uint32_t maxDataBytes = std::numeric_limits<std::uint32_t>::max() - riffOverhead;

std::uint16_t read16(const std::uint8_t* bytes)
{
    return static_cast<std::uint16_t>(bytes[0] | (std::uint16_t(bytes[1]) << 8));
}

std::uint32_t read32(const std::uint8_t* bytes)
{
    return read16(bytes) | (std::uint32_t(read16(bytes + 2)) << 16);
}

void put16(std::uint8_t* bytes, std::uint16_t value)
{
    bytes[0] = static_cast<std::uint8_t>(value);
    bytes[1] = static_cast<std::uint8_t>(value >> 8);
}

void put32(std::uint8_t* bytes, std::uint32_t value)
{
    put16(bytes, static_cast<std::uint16_t>(value));
    put16(bytes + 2, static_cast<std::uint16_t>(value >> 16));
}

[[noreturn]] void invalidWave()
{
    throw std::runtime_error("Invalid or incomplete WAV file");
}

void readBytes(std::ifstream& file, std::uint8_t* destination, std::size_t size)
{
    if (!file.read(reinterpret_cast<char*>(destination), static_cast<std::streamsize>(size))) {
        invalidWave();
    }
}

} // namespace

WaveWriter::WaveWriter(const std::filesystem::path& path) : file_(path, std::ios::binary)
{
    if (!file_) throw std::runtime_error("Could not open WAV recording");
    writeHeader();
    if (!file_.flush()) throw std::runtime_error("Could not write WAV recording");
}

WaveWriter::~WaveWriter() noexcept
{
    try { finish(); }
    catch (...) {} // Explicit finish() reports write errors to the caller.
}

void WaveWriter::writeHeader()
{
    std::array<std::uint8_t, headerBytes> header{};
    std::memcpy(header.data(), "RIFF", 4);
    put32(header.data() + 4, riffOverhead + dataBytes_);
    std::memcpy(header.data() + 8, "WAVEfmt ", 8);
    put32(header.data() + 16, 16);
    put16(header.data() + 20, pcmFormat);
    put16(header.data() + 22, channels);
    put32(header.data() + 24, wire::sampleRate);
    put32(header.data() + 28, wire::sampleRate * sampleBytes);
    put16(header.data() + 32, sampleBytes);
    put16(header.data() + 34, 8 * sampleBytes);
    std::memcpy(header.data() + 36, "data", 4);
    put32(header.data() + 40, dataBytes_);
    if (!file_.write(reinterpret_cast<const char*>(header.data()), header.size())) {
        throw std::runtime_error("Could not write WAV recording");
    }
}

void WaveWriter::write(const std::uint8_t* samples, std::size_t count)
{
    if (count == 0) return;
    if (count % sampleBytes != 0) throw std::runtime_error("Invalid WAV recording block");
    if (count > maxDataBytes - dataBytes_ ||
        count > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
        throw std::runtime_error("WAV recording exceeds the RIFF size limit");
    }
    if (!file_.write(reinterpret_cast<const char*>(samples), static_cast<std::streamsize>(count))) {
        throw std::runtime_error("Could not write WAV recording");
    }
    dataBytes_ += static_cast<std::uint32_t>(count);
}

void WaveWriter::finish()
{
    if (!file_.is_open()) return;
    file_.seekp(0);
    writeHeader();
    file_.close();
    if (!file_) throw std::runtime_error("Could not write WAV recording");
}

WaveReader::WaveReader(const std::filesystem::path& path)
{
    std::error_code error;
    const auto fileBytes = std::filesystem::file_size(path, error);
    if (error) throw std::runtime_error("Could not open WAV file");
    file_.open(path, std::ios::binary);
    if (!file_) throw std::runtime_error("Could not open WAV file");

    std::array<std::uint8_t, 12> riff;
    readBytes(file_, riff.data(), riff.size());
    const auto riffEnd = std::uint64_t(read32(riff.data() + 4)) + 8;
    if (std::memcmp(riff.data(), "RIFF", 4) != 0 || std::memcmp(riff.data() + 8, "WAVE", 4) != 0 ||
        riffEnd < riff.size() || riffEnd > fileBytes) {
        invalidWave();
    }

    bool foundFormat = false;
    std::uint64_t dataStart = 0;
    for (std::uint64_t position = riff.size(); position + 8 <= riffEnd; ) {
        file_.seekg(static_cast<std::streamoff>(position));
        std::array<std::uint8_t, 8> chunk;
        readBytes(file_, chunk.data(), chunk.size());
        const auto size = read32(chunk.data() + 4);
        const auto start = position + chunk.size();
        position = start + size + (size & 1u);
        if (position > riffEnd) invalidWave();

        if (std::memcmp(chunk.data(), "fmt ", 4) == 0 && !foundFormat) {
            std::array<std::uint8_t, 16> format;
            if (size < format.size()) invalidWave();
            readBytes(file_, format.data(), format.size());
            if (read16(format.data()) != pcmFormat || read16(format.data() + 2) != channels ||
                read32(format.data() + 4) != wire::sampleRate || read16(format.data() + 14) != 8 * sampleBytes) {
                throw std::runtime_error("WAV file must contain 12000 Hz mono 16-bit PCM");
            }
            if (read32(format.data() + 8) != wire::sampleRate * sampleBytes ||
                read16(format.data() + 12) != sampleBytes) {
                invalidWave();
            }
            foundFormat = true;
        } else if (std::memcmp(chunk.data(), "data", 4) == 0 && dataStart == 0) {
            if (size % sampleBytes != 0) invalidWave();
            dataStart = start;
            remainingBytes_ = size;
        }
        if (foundFormat && dataStart != 0) break;
    }
    if (!foundFormat || dataStart == 0 || !file_.seekg(static_cast<std::streamoff>(dataStart))) {
        invalidWave();
    }
}

std::size_t WaveReader::read(std::uint8_t* samples, std::size_t capacity)
{
    constexpr auto maxRead = static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max());
    const auto count = std::min<std::uintmax_t>({capacity, remainingBytes_, maxRead}) / sampleBytes * sampleBytes;
    if (count != 0) readBytes(file_, samples, static_cast<std::size_t>(count));
    remainingBytes_ -= static_cast<std::uint32_t>(count);
    return static_cast<std::size_t>(count);
}

} // namespace kmaudio::detail
