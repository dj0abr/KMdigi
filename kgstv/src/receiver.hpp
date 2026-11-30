#pragma once

#include "protocol.hpp"

#include <functional>
#include <memory>

namespace kmkgstv::detail {

class Receiver {
public:
    using FrameSink = std::function<void(const Header&, const Bits&)>;

    explicit Receiver(FrameSink sink);
    ~Receiver();
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;

    // Headerless little-endian 16-bit PCM at 12 kHz. Calls the sink for CRC-valid frames.
    void push(const std::uint8_t* pcm, std::size_t bytes);
    void reset();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmkgstv::detail
