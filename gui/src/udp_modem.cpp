#include "udp_modem.hpp"
#include "language.hpp"

#include <lwkit/ModuleEvent.hpp>

#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QScopedValueRollback>

#include <algorithm>
#include <utility>

namespace kmdigi {

UdpModem::UdpModem(quint16 controlPort, quint16 guiPort, const char* prefix,
                   int timeout, const char* module, int maxPayloadBytes)
    : udp_(this), controlPort_(controlPort), guiPort_(guiPort), prefix_(prefix),
      timeout_(timeout), module_(module),
      maxDatagramBytes_(std::max(maxPayloadBytes, int(lwkit::maxEventBytes)))
{
    connect(&udp_, &QUdpSocket::readyRead, this, [this] { readPending(true); });
}

quint16 UdpModem::open()
{
    udp_.bindLoopback(guiPort_);
    udp_.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 256 * 1024);
    return udp_.localPort();
}

void UdpModem::close()
{
    udp_.close();
    pending_.clear();
    nextRequest_ = 0;
}

void UdpModem::setControlPort(quint16 port)
{
    controlPort_ = port;
}

void UdpModem::send(const QByteArray& packet)
{
    udp_.send(packet, controlPort_);
}

bool UdpModem::fromModule(const QNetworkDatagram& datagram) const
{
    return datagram.senderAddress() == QHostAddress::LocalHost && datagram.senderPort() == controlPort_;
}

void UdpModem::request(const QByteArray& command)
{
    const QScopedValueRollback<bool> waiting(waitingForReply_, true);
    const QByteArray prefix = prefix_ + QByteArray::number(++nextRequest_) + ' ';
    const auto message = prefix + command;
    const auto ok = prefix + "OK";
    const auto error = prefix + "ERR\n";
    if (message.size() > 65'507) {
        throw UiError<std::invalid_argument>([] { return tr("UDP-Befehl ist zu lang."); });
    }

    constexpr int retryInterval = 150;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeout_) {
        try {
            send(message);
        } catch (const std::exception& exception) {
            throw UiError<ModemTransportError>(errorText(exception));
        }
        const auto retryAt = std::min<qint64>(timer.elapsed() + retryInterval, timeout_);
        while (timer.elapsed() < retryAt) {
            if (!udp_.hasPendingDatagrams() &&
                !udp_.waitForReadyRead(std::max<qint64>(0, retryAt - timer.elapsed()))) {
                break;
            }
            const auto datagram = udp_.receiveDatagram(maxDatagramBytes_ + 1);
            const auto packet = datagram.data();
            if (!fromModule(datagram) || packet.size() > maxDatagramBytes_) {
                continue;
            }
            if (packet == ok || packet.startsWith(error)) {
                if (!pending_.isEmpty()) {
                    QMetaObject::invokeMethod(this, [this] { readPending(); }, Qt::QueuedConnection);
                }
                if (packet == ok) {
                    return;
                }
                throw std::runtime_error(packet.mid(error.size()).constData());
            }
            pending_.append(packet);
        }
    }
    throw UiError<ModemTransportError>([module = module_] {
        return tr("Zeitüberschreitung bei der UDP-Antwort von %1.").arg(QString::fromLatin1(module));
    });
}

void UdpModem::dispatch(const QByteArray& packet)
{
    if (packet.startsWith("KME1")) {
        handleEvent(packet);
    } else {
        handlePayload(packet);
    }
}

void UdpModem::readPending(bool notified)
{
    if (waitingForReply_) {
        return;
    }
    for (const auto& packet : std::exchange(pending_, {})) {
        dispatch(packet);
    }
    // Drain a readyRead notification even if a synchronous request already
    // consumed its datagram. Qt rearms UDP notifications on receiveDatagram().
    while (udp_.state() == QAbstractSocket::BoundState &&
           (std::exchange(notified, false) || udp_.hasPendingDatagrams())) {
        const auto datagram = udp_.receiveDatagram(maxDatagramBytes_ + 1);
        if (fromModule(datagram) && datagram.data().size() <= maxDatagramBytes_) {
            dispatch(datagram.data());
        }
    }
}

} // namespace kmdigi
