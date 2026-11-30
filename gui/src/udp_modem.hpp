#pragma once

#include "modes.hpp"
#include "udp_rxtx.hpp"

#include <QCoreApplication>

#include <stdexcept>

class QNetworkDatagram;

namespace kmdigi {

class ModemTransportError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class UdpModem : public Modem {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::UdpModem)

protected:
    UdpModem(quint16 controlPort, quint16 guiPort, const char* prefix, int timeout,
             const char* module, int maxPayloadBytes = 0);

    quint16 open();
    void close();
    void setControlPort(quint16 port);
    void send(const QByteArray& packet);
    void request(const QByteArray& command);
    void readPending(bool notified = false);

private:
    bool fromModule(const QNetworkDatagram& packet) const;
    void dispatch(const QByteArray& packet);
    virtual void handlePayload(const QByteArray& packet) = 0;
    virtual void handleEvent(const QByteArray& packet) { emit eventReceived(packet); }

    UdpRxTx udp_;
    quint16 controlPort_;
    const quint16 guiPort_;
    const QByteArray prefix_;
    const int timeout_;
    const char* const module_;
    const int maxDatagramBytes_;
    QList<QByteArray> pending_;
    std::uint32_t nextRequest_ = 0;
    bool waitingForReply_ = false;
};

} // namespace kmdigi
