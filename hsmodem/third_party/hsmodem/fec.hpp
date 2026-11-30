// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstdint>

namespace kmhsmodem::detail {

bool reconstruct(const std::array<std::uint8_t, 255>& encoded,
                 std::array<std::uint8_t, 223>& decoded);

} // namespace kmhsmodem::detail
