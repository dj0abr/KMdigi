/*
* High Speed modem to transfer data in a 2,7kHz SSB channel
* =========================================================
* Author: DJ0ABR
*
*   (c) DJ0ABR
*   www.dj0abr.de
*
*   This program is free software; you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation; either version 2 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program; if not, write to the Free Software
*   Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
* 
*/

#include "fec.hpp"

#include "fec/schifra_reed_solomon_decoder.hpp"

namespace kmhsmodem::detail {

bool reconstruct(const std::array<std::uint8_t, 255>& encoded,
                 std::array<std::uint8_t, 223>& decoded)
{
    // The original HS-Modem uses RS(255,223), GF(256) with polynomial 0x187
    // and generator roots alpha^120 through alpha^151.
    static const schifra::galois::field field(8, schifra::galois::primitive_polynomial_size06,
                                            schifra::galois::primitive_polynomial06);
    static const schifra::reed_solomon::decoder<255, 32, 223> decoder(field, 120);
    schifra::reed_solomon::block<255, 32> block;
    std::copy(encoded.begin(), encoded.end(), block.data);
    if (!decoder.decode(block)) {
        return false;
    }
    std::copy_n(block.data, decoded.size(), decoded.begin());
    return true;
}

} // namespace kmhsmodem::detail
