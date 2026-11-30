// SPDX-License-Identifier: GPL-3.0-or-later
// Protocol adapted from hs-stv and QO100_TRX2/external/mmdecoder/data_collector.py.
#pragma once

#include "frame_decoder.hpp"

#include <QByteArray>
#include <QString>

#include <deque>
#include <map>
#include <vector>

namespace kmmmbake::detail {

class BulletinAssembler {
public:
    // Empty until a complete, verified bulletin is available.
    QString accept(const ReceivedFrame& frame);
    // Keep partial files for repeats, but require a new file header after a gap.
    void resetStream() { active_.clear(); }

private:
    struct Transfer {
        QString filename;
        unsigned kind = 0;
        unsigned fileId = 0;
        unsigned size = 0;
        unsigned received = 0;
        std::vector<std::optional<Payload>> blocks;
        std::uint64_t used = 0;
    };

    std::map<QByteArray, Transfer> partials_;
    QByteArray active_;
    std::deque<QByteArray> delivered_;
    std::uint64_t clock_ = 0;
};

} // namespace kmmmbake::detail
