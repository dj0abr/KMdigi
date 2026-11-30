#include "udp_modem.hpp"
#include "language.hpp"

#include <KMkgstv/ImagePacket.hpp>
#include <KMkgstv/KMkgstv.hpp>

#include <optional>

namespace kmdigi {
namespace {

using namespace kmkgstv::wire;

class KgstvInterface final : public UdpModem {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::KgstvInterface)

public:
    KgstvInterface() : UdpModem(controlPort, guiPort, controlPrefix, 1500, "libKMkgstv") {}

    void enable(ModemPorts ports) override
    {
        open();
        try {
            worker_.emplace().startUdpControl();
            request("ENABLE " + QByteArray::number(ports.receiveAudio) + ' ' +
                    QByteArray::number(ports.session) + ' ' + QByteArray::number(ports.receiveMode) +
                    ' ' + QByteArray::number(ports.transmitAudio));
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
                // Joining the worker also releases the PCM port.
            }
            worker_.reset();
            readPending();
        }
        close();
    }

    void setReceiveMode(int mode) override { request("RX_MODE " + QByteArray::number(mode)); }

    void startTransmit(const QString& file, int mode, const QString& callsign) override
    {
        if (mode != int(kmkgstv::Mode::msk) && mode != int(kmkgstv::Mode::fsk4)) {
            throw UiError<std::invalid_argument>([] { return tr("Ungültige KG-STV-Sendemodulation."); });
        }
        const auto name = callsign.toUtf8();
        if (!validCallsign({name.constData(), std::size_t(name.size())})) {
            throw UiError<std::invalid_argument>([] { return tr("Ungültiges KG-STV-Rufzeichen."); });
        }
        request("TX_START " + QByteArray::number(mode) + ' ' + name + '\n' + file.toUtf8());
    }

    void stopTransmit() override { request("TX_STOP"); }

private:
    void handlePayload(const QByteArray& packet) override
    {
        if (packet.startsWith("KGST") && packet.size() <= int(kmkgstv::maxImageDatagramBytes)) {
            emit payloadReceived(packet);
        }
    }

    std::optional<kmkgstv::KgstvInterface> worker_;
};

} // namespace

std::unique_ptr<Modem> makeKgstvInterface()
{
    return std::make_unique<KgstvInterface>();
}

} // namespace kmdigi
