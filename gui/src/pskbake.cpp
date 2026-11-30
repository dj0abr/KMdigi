#include "udp_modem.hpp"
#include "language.hpp"

#include <KMpskbake/KMpskbake.hpp>
#include <lwkit/ModuleEvent.hpp>

#include <QCoreApplication>
#include <QFont>
#include <QFrame>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextCursor>
#include <QVBoxLayout>

#include <array>
#include <optional>

namespace kmdigi {
namespace {

using namespace kmpskbake::wire;

class PskBakeModem final : public UdpModem {
public:
    PskBakeModem() : UdpModem(capturePort, guiPort, "", 0, "libKMpskbake") {}

    void enable(ModemPorts ports) override
    {
        open();
        try {
            worker_.emplace().start();
        } catch (...) {
            disable();
            throw;
        }
        session_ = ports.session;
        publishEvent({lwkit::EventKind::ready, session_});
    }

    void disable() noexcept override
    {
        worker_.reset();
        close();
    }

    void stopTransmit() override {}

private:
    void handlePayload(const QByteArray& packet) override
    {
        constexpr int prefixBytes = sizeof(textPrefix) - 1;
        if (packet.size() > prefixBytes && packet.startsWith(textPrefix)) {
            emit payloadReceived(packet.mid(prefixBytes));
        }
    }

    void handleEvent(const QByteArray& packet) override
    {
        lwkit::ModuleEvent event{};
        if (lwkit::decodeEvent(packet.constData(), packet.size(), event) &&
            event.kind == lwkit::EventKind::failed && event.session == 0) {
            // The decoder has fixed ports and no session configuration.
            event.session = session_;
            publishEvent(event);
        }
    }

    void publishEvent(lwkit::ModuleEvent event)
    {
        std::array<std::uint8_t, lwkit::maxEventBytes> packet;
        const auto size = lwkit::encodeEvent(event, packet);
        emit eventReceived(QByteArray(reinterpret_cast<const char*>(packet.data()), size));
    }

    std::optional<kmpskbake::PskBakeInterface> worker_;
    std::uint32_t session_ = 0;
};

class PskBakePage final : public ModePage {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::PskBakePage)

public:
    explicit PskBakePage(QWidget* parent) : ModePage(parent)
    {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* panel = new QFrame;
        panel->setObjectName(QStringLiteral("panel"));
        auto* panelLayout = new QVBoxLayout(panel);
        text_ = new QPlainTextEdit;
        text_->setObjectName(QStringLiteral("pskBakeText"));
        retranslateOnLanguageChange(this, [this] {
            text_->setAccessibleName(tr("Bakentext"));
            text_->setPlaceholderText(tr("Warte auf Bakentext. Das kann bis zu 1 Minute dauern.\n"
                                         "Bakenmitte auf die Markierung bei 1500 Hz abstimmen."));
        });
        QFont font(QStringLiteral("monospace"));
        font.setStyleHint(QFont::Monospace);
        text_->setFont(font);
        text_->setLineWrapMode(QPlainTextEdit::NoWrap);
        text_->setReadOnly(true);
        text_->setMaximumBlockCount(2000);
        panelLayout->addWidget(text_);
        layout->addWidget(panel);
    }

    void setRadioState(bool, bool) override {}
    void resetReceive() override {}

    void receive(const QByteArray& payload) override
    {
        auto* scroll = text_->verticalScrollBar();
        const bool follow = scroll->value() == scroll->maximum() && !text_->textCursor().hasSelection();
        QTextCursor append(text_->document());
        append.movePosition(QTextCursor::End);
        append.insertText(QString::fromLatin1(payload));
        if (follow) {
            scroll->setValue(scroll->maximum());
        }
    }

private:
    QPlainTextEdit* text_;
};

} // namespace

ModeSpec pskBakeMode()
{
    return {QStringLiteral("pskbake"), QT_TRANSLATE_NOOP("Modes", "QO100-PSK-Bake"),
            {500, 2500, 250, {{1500, QStringLiteral("PSK")}}, 0, 0, kmaudio::SpectrumResolution::narrowband},
            []() -> std::unique_ptr<Modem> { return std::make_unique<PskBakeModem>(); },
            [](QWidget* parent) -> ModePage* { return new PskBakePage(parent); },
            nullptr, false};
}

} // namespace kmdigi
