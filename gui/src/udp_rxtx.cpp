#include "udp_rxtx.hpp"
#include "language.hpp"

#include <stdexcept>

namespace kmdigi {

void UdpRxTx::bindLoopback(quint16 port)
{
    if (!bind(QHostAddress::LocalHost, port, DontShareAddress)) {
        throw UiError([port, detail = errorString()] {
            return tr("UDP-Port %1: %2").arg(port).arg(detail);
        });
    }
}

void UdpRxTx::send(const QByteArray& datagram, quint16 port)
{
    if (writeDatagram(datagram, QHostAddress::LocalHost, port) != datagram.size()) {
        throw std::runtime_error(errorString().toStdString());
    }
}

} // namespace kmdigi
