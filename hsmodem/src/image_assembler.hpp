// SPDX-License-Identifier: GPL-3.0-or-later
// C++ adaptation of HS-Modem oscardata receivefile.cs / ArraySend.cs, DJ0ABR.
#pragma once
#include "protocol.hpp"
#include <map>
#include <optional>
namespace kmhsmodem::detail {
struct ImageUpdate {
    std::string filename;
    std::size_t jpegBytes = 0;
    std::size_t blockIndex = 0;
    Payload block{};
    std::vector<std::uint8_t> jpeg; // Present only when all blocks and the JPEG markers are valid.
    bool begin = false;
    bool end = false;
    bool matchesId = false;
};
class ImageAssembler {
public:
    std::optional<ImageUpdate> accept(const ReceivedFrame& frame);
    void resetStream() { active_.clear(); } // Keep cached blocks; require a new header.
private:
    struct Partial {
        std::string filename;
        unsigned id = 0, base = 0;
        std::size_t size = 0;
        std::vector<Payload> blocks;
        std::vector<bool> valid, fresh; // Cached preview vs. confirmed in this transmission.
        std::uint64_t used = 0;
        bool receiving = false, dataSeen = false, completed = false;
    };
    std::map<std::string, Partial> partials_;
    std::string active_;
    std::uint64_t clock_ = 0;
};
}
