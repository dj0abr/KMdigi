#include "image_view.hpp"
#include "language.hpp"
#include "modes.hpp"
#include "settings.hpp"

#include <KMsstv/ImagePacket.hpp>

#include <QCoreApplication>
#include <QBitArray>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace kmdigi {
namespace {

using kmsstv::ImageMessage;
using kmsstv::ImageMessageType;
using kmsstv::Mode;

QString modeName(Mode mode)
{
    switch (mode) {
    case Mode::martin1: return QStringLiteral("Martin 1");
    case Mode::martin2: return QStringLiteral("Martin 2");
    case Mode::scottie1: return QStringLiteral("Scottie 1");
    case Mode::scottie2: return QStringLiteral("Scottie 2");
    }
    return {};
}

class SstvPage final : public ModePage {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::SstvPage)

public:
    explicit SstvPage(QWidget* parent) : ModePage(parent)
    {
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* txPanel = new QFrame;
        txPanel->setObjectName(QStringLiteral("panel"));
        auto* txLayout = new QVBoxLayout(txPanel);
        auto* txControls = new QHBoxLayout;
        browse_ = new QPushButton;
        modes_ = new QComboBox;
        modes_->setObjectName(QStringLiteral("sstvTxMode"));
        for (const auto mode : {Mode::martin1, Mode::martin2, Mode::scottie1, Mode::scottie2}) {
            modes_->addItem(modeName(mode), static_cast<int>(mode));
        }
        tx_ = new QPushButton;
        tx_->setObjectName(QStringLiteral("sendButton"));
        txControls->addWidget(browse_);
        txControls->addWidget(modes_, 1);
        auto* overlayChoice = new QComboBox;
        txControls->addWidget(overlayChoice);
        txControls->addWidget(tx_);
        txLayout->addLayout(txControls);

        auto* txImage = new ImageView;
        txImage->setAcceptDrops(true);
        txLayout->addWidget(txImage, 1);
        auto* txInfo = new QLabel;
        txInfo->setObjectName(QStringLiteral("sstvTxInfo"));
        txInfo->setTextFormat(Qt::PlainText);
        txInfo->setWordWrap(true);
        txLayout->addWidget(txInfo);
        transmitImage_ = new TxImage(*txImage, *txInfo, *overlayChoice,
                                    QSize(kmsstv::imageWidth, kmsstv::imageHeight),
                                    Qt::KeepAspectRatio, this);
        txProgress_ = new QProgressBar;
        txLayout->addWidget(txProgress_);
        layout->addWidget(txPanel, 1);

        auto* rxPanel = new QFrame;
        rxPanel->setObjectName(QStringLiteral("panel"));
        auto* rxLayout = new QVBoxLayout(rxPanel);
        auto* rxTitle = new QHBoxLayout;
        auto* receiveLabel = new QLabel;
        rxTitle->addWidget(receiveLabel);
        rxInfo_ = new QLabel;
        rxInfo_->setObjectName(QStringLiteral("sstvRxInfo"));
        rxTitle->addWidget(rxInfo_, 1);
        rxLayout->addLayout(rxTitle);
        rxImage_ = new ImageView;
        rxLayout->addWidget(rxImage_, 1);
        rxProgress_ = new QProgressBar;
        rxProgress_->setRange(0, kmsstv::imageHeight);
        rxProgress_->setValue(0);
        rxLayout->addWidget(rxProgress_);
        layout->addWidget(rxPanel, 1);

        connect(transmitImage_, &TxImage::changed, this, [this] {
            setRadioState(ready_, transmitting_);
        });
        connect(browse_, &QPushButton::clicked, this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("SSTV-Sendebild"),
                transmitImage_->sourceFile(), tr("Bilder (*.png *.jpg *.jpeg *.bmp);;Alle Dateien (*)"),
                nullptr, QFileDialog::DontUseNativeDialog);
            if (!path.isEmpty()) {
                transmitImage_->load(path);
            }
        });
        txImage->dropped = [this](const QString& file) {
            if (!transmitting_) {
                transmitImage_->load(file);
            }
        };
        connect(tx_, &QPushButton::clicked, this, [this] {
            if (transmitting_) {
                emit stopRequested();
            } else {
                emit startRequested(transmitImage_->file(), modes_->currentData().toInt());
            }
        });
        setRadioState(false, false);
        resetReceive();
        retranslateOnLanguageChange(this, [this, txImage, receiveLabel] {
            browse_->setText(tr("Bild öffnen …"));
            txImage->setPlaceholder(tr("Bild hier ablegen oder über „Bild öffnen“ auswählen"));
            receiveLabel->setText(tr("Empfang"));
            rxImage_->setPlaceholder(tr("Warte auf Bildempfang"));
            rxProgress_->setFormat(tr("RX %v / %m Zeilen"));
            updateTransmitLabels();
            if (!rxInfo_->text().isEmpty()) {
                updateReceiveStatus();
            }
        });
    }

    TxImage* transmitImage() override { return transmitImage_; }

    void bindSettings(QSettings& config) override
    {
        settings::bindChoice(config, *modes_, settings::sstvTxMode);
    }

    void setRadioState(bool ready, bool transmitting) override
    {
        ready_ = ready;
        transmitting_ = transmitting;
        transmitImage_->setTransmitting(transmitting);
        browse_->setEnabled(!transmitting);
        modes_->setEnabled(!transmitting);
        tx_->setEnabled(ready && (transmitting || transmitImage_->ready()));
        txProgress_->setRange(0, transmitting ? 0 : 100);
        txProgress_->setValue(0);
        updateTransmitLabels();
    }

    void resetReceive() override { imageId_ = 0; }

    void receive(const QByteArray& payload) override
    {
        ImageMessage message;
        if (!kmsstv::decodeImagePacket(payload.constData(), std::size_t(payload.size()), message) ||
            message.imageId < imageId_) {
            return;
        }
        if (message.imageId != imageId_) {
            imageId_ = message.imageId;
            image_ = QImage(kmsstv::imageWidth, kmsstv::imageHeight, QImage::Format_RGB888);
            image_.fill(Qt::black);
            rows_.fill(false);
            sync_.fill(false);
            ended_ = complete_ = imageEmitted_ = false;
            rxMode_ = message.mode;
            rxImage_->setImage(image_);
        }
        if (message.type == ImageMessageType::line) {
            std::copy(message.rgb.begin(), message.rgb.end(), image_.scanLine(message.row));
            rows_.setBit(message.row);
            sync_.setBit(message.row, message.synchronized);
            rxImage_->setImage(image_);
        } else if (message.type == ImageMessageType::end) {
            ended_ = true;
            complete_ = message.complete;
        }
        updateReceiveStatus();
        // The modem can report a gap even when it delivered every image row.
        if (ended_ && !imageEmitted_ && rows_.count(true) == kmsstv::imageHeight) {
            imageEmitted_ = true;
            emit imageReceived(image_);
        }
    }

private:
    void updateTransmitLabels()
    {
        tx_->setText(transmitting_ ? tr("Stopp") : tr("Senden"));
        txProgress_->setFormat(ready_ ? tr("TX bereit") : tr("TX inaktiv"));
    }

    void updateReceiveStatus()
    {
        const auto count = rows_.count(true);
        auto status = tr("%1 · Sync %2 / %3")
                          .arg(modeName(rxMode_)).arg(sync_.count(true)).arg(count);
        if (ended_ && complete_ && count == kmsstv::imageHeight) {
            status += tr(" · Vollständig");
        }
        rxInfo_->setText(status);
        rxProgress_->setValue(count);
    }

    QComboBox* modes_;
    QPushButton* browse_;
    QPushButton* tx_;
    QLabel* rxInfo_;
    TxImage* transmitImage_;
    ImageView* rxImage_;
    QProgressBar* txProgress_;
    QProgressBar* rxProgress_;
    QImage image_;
    QBitArray rows_{kmsstv::imageHeight};
    QBitArray sync_{kmsstv::imageHeight};
    std::uint64_t imageId_ = 0;
    Mode rxMode_ = Mode::martin1;
    bool ended_ = false;
    bool complete_ = false;
    bool imageEmitted_ = false;
    bool ready_ = false;
    bool transmitting_ = false;
};

} // namespace

ModeSpec sstvMode()
{
    return {QStringLiteral("sstv"), QT_TRANSLATE_NOOP("Modes", "SSTV"),
            {0, 4000, 1000, {{1200, QStringLiteral("Sync")}, {1500, {}}, {2300, {}}}, 1500, 2300},
            makeSstvInterface,
            [](QWidget* parent) -> ModePage* { return new SstvPage(parent); },
            [](int mode) {
                const auto name = modeName(static_cast<Mode>(mode)).remove(QLatin1Char(' ')).toUpper();
                return name.isEmpty() ? QString{} : QStringLiteral("SSTV ") + name;
            }};
}

} // namespace kmdigi
