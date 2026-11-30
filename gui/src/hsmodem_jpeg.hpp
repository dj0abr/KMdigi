#pragma once

#include <QImage>

#include <optional>
#include <string_view>
#include <vector>

namespace kmdigi {

QByteArray encodeRestartJpeg(const QImage& image, int quality);

// The last offset is past EOI. All other offsets point at the start of an
// independently decodable MCU row, just after SOS or a restart marker.
struct RestartJpeg {
    QByteArray header;
    QSize size;
    int stripHeight;
    int heightOffset;
    std::vector<int> offsets;

    int stripCount() const { return int(offsets.size()) - 1; }
    QImage decodeStrip(const QByteArray& jpeg, int strip) const;
};

std::optional<RestartJpeg> readRestartJpeg(std::string_view receivedPrefix, int fileBytes);

} // namespace kmdigi
