#include "hsmodem_jpeg.hpp"
#include "language.hpp"

#include <QBuffer>
#include <QCoreApplication>
#include <QImageReader>
#include <QtEndian>

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <utility>

#include <jpeglib.h>

namespace kmdigi {
namespace {

// A JPEG APP15 segment before SOS. Its big-endian offsets are relative to
// the start of the entropy data, so adding the index doesn't change them.
constexpr std::string_view indexSignature = "KMdigiRST\x01";
constexpr unsigned app15 = 0xef;
constexpr unsigned sof0 = 0xc0;
constexpr unsigned dri = 0xdd;
constexpr unsigned sos = 0xda;
constexpr unsigned rst0 = 0xd0;
constexpr unsigned eoi = 0xd9;
constexpr char endMarker[] = "\xff\xd9";

struct JpegError {
    jpeg_error_mgr manager;
    std::jmp_buf target;
    char message[JMSG_LENGTH_MAX];
};

struct JpegCompressor {
    jpeg_compress_struct codec{};
    JpegError error{};
    unsigned char* data = nullptr;
    unsigned long size = 0;

    ~JpegCompressor()
    {
        jpeg_destroy_compress(&codec);
        std::free(data);
    }
};

void jpegFailure(j_common_ptr codec)
{
    auto& error = *reinterpret_cast<JpegError*>(codec->err);
    codec->err->format_message(codec, error.message);
    std::longjmp(error.target, 1);
}

struct ScanHeader {
    QSize size;
    int stripHeight = 0;
    int heightOffset = 0;
    int scanMarker = 0;
    int scanStart = 0;
    std::string_view index;
};

unsigned byte(std::string_view bytes, int at)
{
    return static_cast<unsigned char>(bytes[at]);
}

std::optional<ScanHeader> readScanHeader(std::string_view bytes)
{
    if (bytes.substr(0, 2) != "\xff\xd8") {
        return {};
    }
    ScanHeader header;
    int mcuWidth = 0;
    int restartInterval = 0;
    int components = 0;
    const auto size = int(bytes.size());
    for (int marker = 2; marker + 4 <= size;) {
        if (byte(bytes, marker) != 0xff) {
            return {};
        }
        const auto type = byte(bytes, marker + 1);
        const int length = qFromBigEndian<quint16>(bytes.data() + marker + 2);
        const int end = marker + 2 + length;
        const int body = marker + 4;
        if (length < 2 || end > size) {
            return {};
        }

        if (type == sof0) {
            if (components != 0 || length < 11) {
                return {};
            }
            components = int(byte(bytes, body + 5));
            if ((components != 1 && components != 3) || length != 8 + 3 * components ||
                byte(bytes, body) != 8) {
                return {};
            }
            header.heightOffset = body + 1;
            const int height = qFromBigEndian<quint16>(bytes.data() + header.heightOffset);
            const int width = qFromBigEndian<quint16>(bytes.data() + body + 3);
            header.size = {width, height};
            for (int i = 0; i < components; ++i) {
                const auto sampling = byte(bytes, body + 7 + 3 * i);
                const int horizontal = int(sampling >> 4);
                const int vertical = int(sampling & 0x0f);
                if (horizontal < 1 || horizontal > 4 || vertical < 1 || vertical > 4) {
                    return {};
                }
                mcuWidth = std::max(mcuWidth, 8 * horizontal);
                header.stripHeight = std::max(header.stripHeight, 8 * vertical);
            }
        } else if (type == dri && length == 4) {
            restartInterval = qFromBigEndian<quint16>(bytes.data() + body);
        } else if (type == app15) {
            const auto payload = bytes.substr(body, length - 2);
            if (payload.substr(0, indexSignature.size()) == indexSignature) {
                header.index = payload.substr(indexSignature.size());
            }
        } else if (type == sos) {
            const auto width = header.size.width();
            const auto height = header.size.height();
            if (header.size.isEmpty() || width > 16'384 || height > 16'384 ||
                qint64(width) * height > 40'000'000 || mcuWidth == 0 ||
                restartInterval != (width + mcuWidth - 1) / mcuWidth ||
                length != 6 + 2 * components || int(byte(bytes, body)) != components ||
                byte(bytes, end - 3) != 0 || byte(bytes, end - 2) != 63 || byte(bytes, end - 1) != 0) {
                return {};
            }
            header.scanMarker = marker;
            header.scanStart = end;
            return header;
        } else if (type != 0xc4 && type != 0xdb && type != 0xfe &&
                   !(type >= 0xe0 && type <= app15)) {
            return {}; // Only baseline JPEG headers are used for the strip preview.
        }
        marker = end;
    }
    return {};
}

void appendIndex(QByteArray& jpeg)
{
    const std::string_view bytes(jpeg.constData(), std::size_t(jpeg.size()));
    const auto header = readScanHeader(bytes);
    if (!header) {
        throw UiError([] {
            return QCoreApplication::translate("HsmodemJpeg", "JPEG-Restart-Intervalle konnten nicht gelesen werden.");
        });
    }
    const int count = (header->size.height() + header->stripHeight - 1) / header->stripHeight;
    QByteArray marker(int(4 + indexSignature.size() + 4 * (count + 1)), '\0');
    marker[0] = char(0xff);
    marker[1] = char(app15);
    qToBigEndian(quint16(marker.size() - 2), marker.data() + 2);
    std::copy(indexSignature.begin(), indexSignature.end(), marker.begin() + 4);
    auto* offsets = marker.data() + 4 + indexSignature.size();

    int intervals = 0;
    for (int at = header->scanStart; at + 1 < jpeg.size(); ++at) {
        if (byte(bytes, at) != 0xff) {
            continue;
        }
        const auto type = byte(bytes, ++at);
        if (type == 0) {
            continue; // Byte stuffing in the Huffman data.
        }
        ++intervals;
        const auto expected = intervals == count ? eoi : rst0 + unsigned((intervals - 1) % 8);
        if (intervals > count || type != expected) {
            throw UiError([] {
                return QCoreApplication::translate("HsmodemJpeg", "Unerwarteter JPEG-Restart-Marker.");
            });
        }
        qToBigEndian(quint32(at + 1 - header->scanStart), offsets + 4 * intervals);
        if (type == eoi && at + 1 == jpeg.size()) {
            jpeg.insert(header->scanMarker, marker);
            return;
        }
    }
    throw UiError([] {
        return QCoreApplication::translate("HsmodemJpeg", "Der JPEG-Restart-Index ist unvollständig.");
    });
}

} // namespace

QByteArray encodeRestartJpeg(const QImage& image, int quality)
{
    const auto rgb = image.convertToFormat(QImage::Format_RGB888);
    if (rgb.isNull()) {
        throw UiError([] {
            return QCoreApplication::translate("HsmodemJpeg", "Das JPEG-Sendebild konnte nicht vorbereitet werden.");
        });
    }
    auto state = std::make_unique<JpegCompressor>();
    auto& codec = state->codec;
    codec.err = jpeg_std_error(&state->error.manager);
    state->error.manager.error_exit = jpegFailure;
    if (setjmp(state->error.target)) {
        throw std::runtime_error(state->error.message);
    }

    jpeg_create_compress(&codec);
    jpeg_mem_dest(&codec, &state->data, &state->size);
    codec.image_width = rgb.width();
    codec.image_height = rgb.height();
    codec.input_components = 3;
    codec.in_color_space = JCS_RGB;
    jpeg_set_defaults(&codec);
    jpeg_set_quality(&codec, quality, TRUE);
    codec.restart_in_rows = 1;
    jpeg_start_compress(&codec, TRUE);
    while (codec.next_scanline < codec.image_height) {
        auto* row = const_cast<JSAMPLE*>(rgb.constScanLine(int(codec.next_scanline)));
        jpeg_write_scanlines(&codec, &row, 1);
    }
    jpeg_finish_compress(&codec);

    QByteArray jpeg(reinterpret_cast<const char*>(state->data), int(state->size));
    appendIndex(jpeg);
    return jpeg;
}

std::optional<RestartJpeg> readRestartJpeg(std::string_view receivedPrefix, int fileBytes)
{
    const auto scan = readScanHeader(receivedPrefix);
    if (!scan || fileBytes <= scan->scanStart) {
        return {};
    }
    const int count = (scan->size.height() + scan->stripHeight - 1) / scan->stripHeight;
    if (scan->index.size() != std::size_t(4 * (count + 1))) {
        return {};
    }

    RestartJpeg result{QByteArray(receivedPrefix.data(), scan->scanStart), scan->size,
                       scan->stripHeight, scan->heightOffset, {}};
    result.offsets.reserve(count + 1);
    const auto scanBytes = quint32(fileBytes - scan->scanStart);
    quint32 previous = 0;
    for (int i = 0; i <= count; ++i) {
        const auto offset = qFromBigEndian<quint32>(scan->index.data() + 4 * i);
        if (offset > scanBytes || (i == 0 ? offset != 0 : offset < previous + 3)) {
            return {};
        }
        result.offsets.push_back(scan->scanStart + int(offset));
        previous = offset;
    }
    if (previous != scanBytes) {
        return {};
    }
    return result;
}

QImage RestartJpeg::decodeStrip(const QByteArray& jpeg, int strip) const
{
    if (strip < 0 || strip >= stripCount()) {
        return {};
    }
    const int first = offsets[strip];
    const int end = offsets[strip + 1];
    const auto expected = strip + 1 == stripCount() ? eoi : rst0 + unsigned(strip % 8);
    if (end > jpeg.size() || static_cast<unsigned char>(jpeg.at(end - 2)) != 0xff ||
        static_cast<unsigned char>(jpeg.at(end - 1)) != expected) {
        return {};
    }

    const int height = std::min(stripHeight, size.height() - strip * stripHeight);
    auto segment = header;
    qToBigEndian(quint16(height), segment.data() + heightOffset);
    segment.append(jpeg.constData() + first, end - first - 2);
    segment.append(endMarker, 2);
    QBuffer buffer(&segment);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "jpeg");
    const QSize dimensions(size.width(), height);
    if (reader.size() != dimensions) {
        return {};
    }
    auto image = reader.read();
    return image.size() == dimensions ? image : QImage{};
}

} // namespace kmdigi
