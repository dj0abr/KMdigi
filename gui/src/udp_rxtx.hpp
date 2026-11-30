#pragma once

#include <QCoreApplication>
#include <QUdpSocket>

namespace kmdigi {

class UdpRxTx final : public QUdpSocket {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::UdpRxTx)

public:
    using QUdpSocket::QUdpSocket;

    void bindLoopback(quint16 port);
    void send(const QByteArray& datagram, quint16 port);
};

} // namespace kmdigi
