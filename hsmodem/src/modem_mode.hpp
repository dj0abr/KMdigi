// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KMhsmodem/HsmodemProtocol.hpp>

namespace kmhsmodem::detail {

struct ModeParameters {
    unsigned sampleRate;
    unsigned bitsPerSymbol;
    unsigned txSamplesPerSymbol;
    unsigned rxDecimation;

    constexpr unsigned frameSymbols() const { return 258 * 8 / bitsPerSymbol; }
    constexpr double pllSampleRate() const { return 2.0 * sampleRate / txSamplesPerSymbol; }
};

constexpr ModeParameters parameters(Mode mode)
{
    return mode == Mode::apsk8 ? ModeParameters{48'000, 3, 24, 6}
                              : ModeParameters{44'100, 2, 20, 5};
}

} // namespace kmhsmodem::detail
