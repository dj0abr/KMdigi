#include "udp_modem.hpp"

#include <KMwaterfalltext/KMwaterfalltext.hpp>

#include <optional>

namespace kmdigi {
namespace {

using namespace kmwaterfalltext::wire;

class WaterfallTextInterface final : public UdpModem {
public:
    WaterfallTextInterface() : UdpModem(controlPort, guiPort, controlPrefix, 5000, "libKMwaterfalltext") {}

    void enable(ModemPorts ports) override
    {
        open();
        try {
            worker_.emplace().startUdpControl();
            request("ENABLE " + QByteArray::number(ports.transmitAudio) + ' ' +
                    QByteArray::number(ports.session));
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
                // Joining the worker stops transmission even if the UDP request failed.
            }
            worker_.reset();
            readPending();
        }
        close();
    }

    void startWaterfallText(const QString& text, int rowMs, int level) override
    {
        request("CONFIG " + QByteArray::number(rowMs) + ' ' + QByteArray::number(level));
        request("TX_START\n" + text.toUtf8());
    }

    void stopTransmit() override { request("TX_STOP"); }

private:
    void handlePayload(const QByteArray&) override {}

    std::optional<kmwaterfalltext::WaterfallTextInterface> worker_;
};

} // namespace

std::unique_ptr<Modem> makeWaterfallTextInterface()
{
    return std::make_unique<WaterfallTextInterface>();
}

} // namespace kmdigi
