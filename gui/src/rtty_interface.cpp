#include "udp_modem.hpp"
#include "language.hpp"

#include <KMrtty/KMrtty.hpp>

#include <algorithm>
#include <optional>
#include <stdexcept>

namespace kmdigi {
namespace {

using namespace kmrtty::wire;
class RttyInterface final : public UdpModem {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::RttyInterface)

public:
    RttyInterface() : UdpModem(controlPort, guiPort, controlPrefix, 1500, "libKMrtty") {}

    void enable(ModemPorts ports) override
    {
        open();
        try {
            worker_.emplace().startUdpControl();
            textHeader_ = textPrefix + QByteArray::number(ports.session) + '\n';
            request("ENABLE " + QByteArray::number(ports.receiveAudio) + ' ' +
                    QByteArray::number(ports.transmitAudio) + ' ' + QByteArray::number(ports.session));
        } catch (...) {
            reset();
            throw;
        }
    }

    void disable() noexcept override
    {
        if (worker_) {
            try {
                request("DISABLE");
                readPending();
            } catch (const std::exception&) {
                // Destroying the worker also releases its PCM port.
            }
        }
        reset();
    }

    void startTransmit(const QString&, int, const QString&) override { request("TX_START"); }
    void stopTransmit() override { request("TX_STOP"); }

    void sendText(const QByteArray& text) override
    {
        constexpr int maxBatchBytes = 8192;
        if (text.size() > maxBatchBytes) {
            throw UiError([] {
                return tr("RTTY-Sendepuffer voll. Text in kleineren Abschnitten eingeben.");
            });
        }

        const auto size = static_cast<int>(text.size());
        for (int start = 0; start < size;) {
            auto end = std::min(start + maxTextBytes, size);
            if (end < size) {
                // Keep UTF-8 characters together across datagram boundaries.
                while (end > start && (static_cast<unsigned char>(text.at(end)) & 0xc0) == 0x80) {
                    --end;
                }
            }
            if (end == start) {
                throw UiError([] { return tr("RTTY-Sendetext ist kein gültiges UTF-8."); });
            }
            send(textHeader_ + text.mid(start, end - start));
            start = end;
        }
    }

private:
    void reset()
    {
        worker_.reset();
        close();
        textHeader_.clear();
    }

    void handlePayload(const QByteArray& packet) override
    {
        if (packet.startsWith(textHeader_) && packet.size() > textHeader_.size() &&
            packet.size() <= textHeader_.size() + maxTextBytes) {
            emit payloadReceived(packet.mid(textHeader_.size()));
        }
    }

    std::optional<kmrtty::RttyInterface> worker_;
    QByteArray textHeader_;
};

} // namespace

std::unique_ptr<Modem> makeRttyInterface()
{
    return std::make_unique<RttyInterface>();
}

} // namespace kmdigi
