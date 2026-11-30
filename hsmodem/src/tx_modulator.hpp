// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "modem_mode.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace kmhsmodem::detail {
class SymbolSource {
public:
    virtual ~SymbolSource() = default;
    static constexpr unsigned silence = ~0u;
    virtual unsigned next() = 0; // MSB-first logical symbols, or zero-baseband silence.
};
// No GUI, audio device, thread or operating-system dependencies.
// Keep one instance for the whole transmission, including partial symbols.
class TxModulator {
public:
    static constexpr unsigned carrierHz = 1500;
    static constexpr unsigned pilotHz = 100;
    explicit TxModulator(Mode mode = Mode::apsk8);
    ~TxModulator();
    TxModulator(const TxModulator&) = delete;
    TxModulator& operator=(const TxModulator&) = delete;
    // Mono float audio; gain 1 maps the maximum possible data+pilot peak to
    // digital full scale. Fixed normalization, no AGC/clipping; 5-ms gain ramp.
    void render(float* output, std::size_t frames, SymbolSource& source, float gain);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
