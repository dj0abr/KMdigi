#include "udp_modem.hpp"

#include <KMsstv/ImagePacket.hpp>
#include <KMsstv/KMsstv.hpp>

#include <optional>

namespace kmdigi {
namespace {

using namespace kmsstv::wire;

class SstvInterface final : public UdpModem {
public:
    SstvInterface() : UdpModem(controlPort, guiPort, controlPrefix, 5000, "libKMsstv") {}

    void enable(ModemPorts ports) override
    {
        open();
        try {
            worker_.emplace().startUdpControl();
            request("ENABLE " + QByteArray::number(ports.receiveAudio) + ' ' +
                    QByteArray::number(ports.transmitAudio) + ' ' + QByteArray::number(ports.session));
        } catch (...) {
            worker_.reset();
            close();
            throw;
        }
    }

    void disable() noexcept override
    {
        if (worker_) {
            try {
                request("DISABLE");
            } catch (const std::exception&) {
                // Joining the worker also releases the PCM port and finishes the current RX image.
            }
            worker_.reset();
            readPending();
        }
        close();
    }

    void startTransmit(const QString& file, int mode, const QString&) override
    {
        request("TX_START " + QByteArray::number(mode) + '\n' + file.toUtf8());
    }

    void stopTransmit() override { request("TX_STOP"); }

private:
    void handlePayload(const QByteArray& packet) override
    {
        if (packet.startsWith("KSST") && packet.size() <= int(kmsstv::maxImageDatagramBytes)) {
            emit payloadReceived(packet);
        }
    }

    std::optional<kmsstv::SstvInterface> worker_;
};

} // namespace

std::unique_ptr<Modem> makeSstvInterface()
{
    return std::make_unique<SstvInterface>();
}

} // namespace kmdigi
