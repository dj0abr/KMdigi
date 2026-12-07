#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>

namespace kmaudio::detail {

class WaveWriter {
public:
    explicit WaveWriter(const std::filesystem::path& path);
    ~WaveWriter() noexcept;

    void write(const std::uint8_t* samples, std::size_t count);
    void finish();

private:
    void writeHeader();

    std::ofstream file_;
    std::uint32_t dataBytes_ = 0;
};

class WaveReader {
public:
    explicit WaveReader(const std::filesystem::path& path);

    std::size_t read(std::uint8_t* samples, std::size_t capacity);
    bool finished() const noexcept { return remainingBytes_ == 0; }

private:
    std::ifstream file_;
    std::uint32_t remainingBytes_ = 0;
};

} // namespace kmaudio::detail
