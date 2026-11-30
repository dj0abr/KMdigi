#include "hsmodem_jpeg.hpp"
#include "image_view.hpp"
#include "udp_modem.hpp"

#include <KMhsmodem/ImagePacket.hpp>
#include <KMhsmodem/KMhsmodem.hpp>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QTemporaryDir>

#include <optional>

namespace kmdigi {
namespace {

using namespace kmhsmodem::wire;

QByteArray encodeJpeg(const QString& file)
{
    const QSize limit(640, 480);
    auto preview = readImagePreview(file, limit);
    if (preview.image.isNull()) {
        throw UiError(std::move(preview.error));
    }
    if (preview.image.width() > limit.width() || preview.image.height() > limit.height()) {
        preview.image = preview.image.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    QImage image(preview.image.size(), QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.drawImage(QPoint{}, preview.image);
    painter.end();

    for (int quality = 90; quality >= 25; quality -= 5) {
        auto jpeg = encodeRestartJpeg(image, quality);
        if (jpeg.size() <= int(maxTxJpegBytes)) {
            return jpeg;
        }
    }
    throw UiError([] {
        return QCoreApplication::translate("kmdigi::HsmodemInterface",
            "Das Sendebild überschreitet die JPEG-Grenze von 200.000 Bytes.");
    });
}

bool usableControlPort(quint16 port, const ModemPorts& ports)
{
    // Keep the fixed lwkit ports available, including unused ports at startup.
    return (port < defaultCapturePort || port > guiPort) &&
           port != ports.receiveAudio && port != ports.transmitAudio;
}

class HsmodemInterface final : public UdpModem {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::HsmodemInterface)

public:
    HsmodemInterface()
        : UdpModem(0, 0, controlPrefix, 4000, "libKMhsmodem",
                   kmhsmodem::maxImageDatagramBytes) {}

    void enable(ModemPorts ports) override
    {
        const auto replyPort = openGuiPort(ports);
        try {
            setControlPort(startWorker(replyPort, ports));
            request("ENABLE " + QByteArray::number(ports.receiveAudio) + ' ' +
                    QByteArray::number(ports.transmitAudio) + ' ' + QByteArray::number(ports.session) +
                    ' ' + QByteArray::number(ports.receiveMode) + " BLOCKS IQ");
            session_ = ports.session;
            receiveMode_ = ports.receiveMode;
        } catch (...) {
            worker_.reset();
            close();
            throw;
        }
    }

    void disable() noexcept override
    {
        session_ = 0;
        if (worker_) {
            try {
                request("DISABLE");
            } catch (const std::exception&) {
                // Joining the worker also releases the PCM port.
            }
            worker_.reset();
            readPending();
        }
        close();
    }

    void setReceiveMode(int mode) override
    {
        request("RX_MODE " + QByteArray::number(mode));
        receiveMode_ = mode;
    }

    void startTransmit(const QString& file, int mode, const QString&) override
    {
        if (!isHsmodemMode(mode)) {
            throw UiError<std::invalid_argument>([] { return tr("Ungültige Sendemodulation."); });
        }
        const auto jpeg = encodeJpeg(file);
        const QTemporaryDir directory(QDir::temp().filePath(QStringLiteral("KMdigi-XXXXXX")));
        const auto basename = QFileInfo(file).completeBaseName().left(46);
        QFile prepared(directory.filePath(basename + QStringLiteral(".jpg")));
        if (!directory.isValid() || !prepared.open(QIODevice::WriteOnly) ||
            prepared.write(jpeg) != jpeg.size() || !prepared.flush()) {
            throw UiError([] { return tr("Das JPEG-Sendebild konnte nicht gespeichert werden."); });
        }
        prepared.close();
        // The worker has read and encoded the JPEG by the time it replies.
        request("TX_START " + QByteArray::number(mode) + '\n' + prepared.fileName().toUtf8());
    }

    void stopTransmit() override { request("TX_STOP"); }

private:
    quint16 openGuiPort(const ModemPorts& ports)
    {
        for (int attempt = 0; attempt < 8; ++attempt) {
            const auto port = open();
            if (usableControlPort(port, ports)) {
                return port;
            }
            close();
        }
        throw UiError([] { return tr("Kein freier UDP-Port für HSmodem-Rückmeldungen gefunden."); });
    }

    quint16 startWorker(quint16 replyPort, const ModemPorts& ports)
    {
        auto& worker = worker_.emplace();
        for (int attempt = 0; attempt < 8; ++attempt) {
            const auto port = worker.startUdpControl(replyPort, 0);
            if (usableControlPort(port, ports)) {
                return port;
            }
            worker.stop();
        }
        throw UiError([] { return tr("Kein freier UDP-Port für die HSmodem-Steuerung gefunden."); });
    }

    void handlePayload(const QByteArray& packet) override
    {
        kmhsmodem::ConstellationPacket iq{};
        if (kmhsmodem::decodeConstellationPacket(packet.constData(), packet.size(), iq)) {
            if (iq.session == session_ && int(iq.mode) == receiveMode_) {
                emit payloadReceived(packet);
            }
            return;
        }
        kmhsmodem::ImageMessage image;
        if (kmhsmodem::decodeImagePacket(packet.constData(), std::size_t(packet.size()), image) &&
            image.session == session_ && int(image.mode) == receiveMode_) {
            emit payloadReceived(packet);
        }
    }

    std::optional<kmhsmodem::HsmodemInterface> worker_;
    std::uint32_t session_ = 0;
    int receiveMode_ = 0;
};

} // namespace

bool isHsmodemMode(int mode)
{
    return mode == int(kmhsmodem::Mode::apsk8) || mode == int(kmhsmodem::Mode::qpsk4410);
}

std::unique_ptr<Modem> makeHsmodemInterface()
{
    return std::make_unique<HsmodemInterface>();
}

} // namespace kmdigi
