#include "constellation_plot.hpp"
#include "language.hpp"
#include "udp_modem.hpp"

#include <KMmmbake/KMmmbake.hpp>
#include <lwkit/ModuleEvent.hpp>

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTextCursor>
#include <QVector>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <optional>

namespace kmdigi {
namespace {

using namespace kmmmbake::wire;

class MmBakeModem final : public UdpModem {
public:
    MmBakeModem()
        : UdpModem(controlPort, guiPort, controlPrefix, 1000, "libKMmmbake", maxDatagramBytes)
    {
    }

    void enable(ModemPorts ports) override
    {
        open();
        session_ = ports.session;
        sessionPrefix_ = textPrefix + QByteArray::number(session_) + ' ';
        try {
            worker_.emplace().start();
            request("ENABLE " + QByteArray::number(ports.receiveAudio) + ' ' +
                    QByteArray::number(session_));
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
                // Joining the worker releases both ports even without a reply.
            }
            worker_.reset();
        }
        close();
    }

    void stopTransmit() override {}

private:
    void handlePayload(const QByteArray& packet) override
    {
        if (packet.startsWith(sessionPrefix_)) {
            emit payloadReceived(packet.mid(sessionPrefix_.size()));
        } else if (packet.startsWith(constellationMagic) && packet.size() >= constellationHeaderBytes &&
                   qFromLittleEndian<quint32>(packet.constData() + 4) == session_) {
            emit payloadReceived(packet);
        }
    }

    void handleEvent(const QByteArray& packet) override
    {
        lwkit::ModuleEvent event{};
        if (lwkit::decodeEvent(packet.constData(), packet.size(), event) &&
            event.kind == lwkit::EventKind::failed && event.session == 0) {
            auto current = packet;
            qToLittleEndian<quint32>(session_, current.data() + 5);
            emit eventReceived(current);
        } else {
            emit eventReceived(packet);
        }
    }

    std::optional<kmmmbake::MmBakeInterface> worker_;
    QByteArray sessionPrefix_;
    std::uint32_t session_ = 0;
};

QPlainTextEdit* textPane(const QString& name)
{
    auto* editor = new QPlainTextEdit;
    editor->setObjectName(name);
    QFont font(QStringLiteral("monospace"));
    font.setStyleHint(QFont::Monospace);
    font.setPointSizeF(std::max(9.0, editor->font().pointSizeF() - 2.0));
    editor->setFont(font);
    editor->setReadOnly(true);
    return editor;
}

QFrame* textPanel(QLabel* label, QPlainTextEdit* editor, QPushButton* button = nullptr)
{
    auto* panel = new QFrame;
    panel->setObjectName(QStringLiteral("panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(9, 6, 9, 8);
    layout->setSpacing(5);
    auto* heading = new QHBoxLayout;
    auto font = label->font();
    font.setBold(true);
    label->setFont(font);
    heading->addWidget(label, 1);
    if (button) {
        heading->addWidget(button);
    }
    layout->addLayout(heading);
    layout->addWidget(editor, 1);
    return panel;
}

void appendSpot(QPlainTextEdit* editor, const QByteArray& text)
{
    auto* scroll = editor->verticalScrollBar();
    const auto position = scroll->value();
    const bool follow = position == scroll->maximum() && !editor->textCursor().hasSelection();
    QTextCursor end(editor->document());
    end.movePosition(QTextCursor::End);
    if (!editor->document()->isEmpty()) {
        end.insertBlock();
    }
    end.insertText(QString::fromUtf8(text));
    scroll->setValue(follow ? scroll->maximum() : position);
}

class MmBakePage final : public ModePage {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::MmBakePage)

public:
    explicit MmBakePage(QWidget* parent) : ModePage(parent),
        cw_(textPane(QStringLiteral("mmBakeCw"))),
        dx_(textPane(QStringLiteral("mmBakeDx"))),
        bulletin_(textPane(QStringLiteral("mmBakeBulletin"))),
        enlarge_(new QPushButton), constellation_(new ConstellationPlot(this))
    {
        constellation_->setObjectName(QStringLiteral("mmBakeConstellation"));
        constellation_->setModulation(QStringLiteral("8APSK"));
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);

        for (auto* editor : {cw_, dx_}) {
            editor->setLineWrapMode(QPlainTextEdit::NoWrap);
            editor->setMaximumBlockCount(1000);
        }
        auto* spots = new QSplitter(Qt::Vertical);
        spots->setChildrenCollapsible(false);
        auto* cwLabel = new QLabel;
        auto* dxLabel = new QLabel;
        auto* bulletinLabel = new QLabel;
        spots->addWidget(textPanel(cwLabel, cw_));
        spots->addWidget(textPanel(dxLabel, dx_));
        spots->setSizes({150, 150});

        enlarge_->setObjectName(QStringLiteral("mmBakeEnlargeBulletin"));
        enlarge_->setEnabled(false);
        connect(enlarge_, &QPushButton::clicked, this, &MmBakePage::openBulletin);
        auto* panes = new QSplitter(Qt::Horizontal, this);
        panes->setChildrenCollapsible(false);
        panes->addWidget(spots);
        panes->addWidget(textPanel(bulletinLabel, bulletin_, enlarge_));
        panes->setSizes({550, 350});
        layout->addWidget(panes);
        retranslateOnLanguageChange(this, [this, cwLabel, dxLabel, bulletinLabel] {
            cwLabel->setText(tr("CW-Skimmer"));
            cw_->setAccessibleName(cwLabel->text());
            cw_->setPlaceholderText(tr("Warte auf CW-Skimmer-Meldungen …"));
            dxLabel->setText(tr("DX-Cluster"));
            dx_->setAccessibleName(dxLabel->text());
            dx_->setPlaceholderText(tr("Warte auf DX-Cluster-Meldungen …"));
            bulletinLabel->setText(tr("Bulletins"));
            bulletin_->setAccessibleName(bulletinLabel->text());
            bulletin_->setPlaceholderText(tr("Warte auf ein Bulletin …"));
            enlarge_->setText(tr("Vergrößern"));
            enlarge_->setAccessibleName(tr("Bulletin vergrößern"));
        });
    }

    QWidget* spectrumSidePanel() override { return constellation_; }
    void setRadioState(bool, bool) override {}

    void resetReceive() override
    {
        bulletinId_ = 0;
        parts_.clear();
        constellation_->clear();
    }

    void receive(const QByteArray& payload) override
    {
        if (payload.startsWith(constellationMagic)) {
            const auto bytes = payload.size() - constellationHeaderBytes;
            if (bytes >= 0 && bytes % constellationPointBytes == 0 &&
                bytes / constellationPointBytes <= maxConstellationPoints &&
                (payload[8] == 0 || payload[8] == 1)) {
                constellation_->setPoints(payload[8] == 1,
                    {payload.constData() + constellationHeaderBytes, std::size_t(bytes)}, constellationScale);
            }
            return;
        }
        const auto newline = payload.indexOf('\n');
        if (newline < 0 || newline + 1 == payload.size()) {
            return;
        }
        const auto header = payload.left(newline);
        const auto text = payload.mid(newline + 1);
        if (header == cwSkimmer) {
            appendSpot(cw_, text);
        } else if (header == dxCluster) {
            appendSpot(dx_, text);
        } else if (header.startsWith("BULLETIN ")) {
            receiveBulletin(header, text);
        }
    }

private:
    void receiveBulletin(const QByteArray& header, const QByteArray& text)
    {
        const auto fields = header.split(' ');
        if (fields.size() != 4 || text.size() > bulletinPartBytes) {
            return;
        }
        const auto id = fields[1].toUInt();
        const auto part = fields[2].toUInt();
        const auto total = fields[3].toUInt();
        if (!id || id < bulletinId_ || !part || part > total || total > maxBulletinParts) {
            return;
        }
        if (id > bulletinId_) {
            bulletinId_ = id;
            parts_ = QVector<QByteArray>(int(total));
            received_ = receivedBytes_ = 0;
        }
        if (parts_.size() != int(total) || !parts_[int(part) - 1].isEmpty()) {
            return;
        }
        receivedBytes_ += text.size();
        if (receivedBytes_ > maxBulletinTextBytes) {
            parts_.clear();
            return;
        }
        parts_[int(part) - 1] = text;
        if (++received_ != parts_.size()) {
            return;
        }
        QByteArray complete;
        complete.reserve(receivedBytes_);
        for (const auto& piece : parts_) {
            complete += piece;
        }
        latestBulletin_ = QString::fromUtf8(complete);
        bulletin_->setPlainText(latestBulletin_);
        enlarge_->setEnabled(true);
        parts_.clear();
    }

    void openBulletin()
    {
        if (!reader_) {
            reader_ = new QDialog(this);
            reader_->setObjectName(QStringLiteral("mmBakeBulletinDialog"));
            reader_->resize(740, 520);
            auto* layout = new QVBoxLayout(reader_);
            enlarged_ = textPane(QStringLiteral("mmBakeEnlargedBulletin"));
            layout->addWidget(enlarged_, 1);
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
            connect(buttons, &QDialogButtonBox::rejected, reader_, &QDialog::close);
            layout->addWidget(buttons);
            retranslateOnLanguageChange(reader_, [this] {
                reader_->setWindowTitle(tr("QO100 MM-Bake · Bulletin"));
                enlarged_->setAccessibleName(tr("Bulletin"));
            });
        }
        if (displayedBulletin_ != latestBulletin_) {
            displayedBulletin_ = latestBulletin_;
            enlarged_->setPlainText(displayedBulletin_);
        }
        reader_->show();
        reader_->raise();
        reader_->activateWindow();
    }

    QPlainTextEdit* cw_;
    QPlainTextEdit* dx_;
    QPlainTextEdit* bulletin_;
    QPushButton* enlarge_;
    ConstellationPlot* constellation_;
    QDialog* reader_ = nullptr;
    QPlainTextEdit* enlarged_ = nullptr;
    QString latestBulletin_;
    QString displayedBulletin_;
    QVector<QByteArray> parts_;
    unsigned bulletinId_ = 0;
    int received_ = 0;
    int receivedBytes_ = 0;
};

} // namespace

ModeSpec mmBakeMode()
{
    return {QStringLiteral("mmbake"), QT_TRANSLATE_NOOP("Modes", "QO100 MM-Bake"),
            {0, 4000, 1000, {{100, QStringLiteral("Pilot"), false}, {1500, QStringLiteral("8APSK")}},
             60, 2940, kmaudio::SpectrumResolution::narrowband},
            []() -> std::unique_ptr<Modem> { return std::make_unique<MmBakeModem>(); },
            [](QWidget* parent) -> ModePage* { return new MmBakePage(parent); },
            nullptr, false};
}

} // namespace kmdigi
