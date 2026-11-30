#include "constellation_plot.hpp"
#include "language.hpp"
#include "hsmodem_jpeg.hpp"
#include "image_view.hpp"
#include "modes.hpp"
#include "settings.hpp"

#include <KMhsmodem/ImagePacket.hpp>
#include <KMkgstv/ImagePacket.hpp>

#include <QCoreApplication>
#include <QBitArray>
#include <QBuffer>
#include <QComboBox>
#include <QFrame>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

#include <bitset>
#include <cstring>
#include <utility>

namespace kmdigi {
namespace {

using namespace kmkgstv;
constexpr int apsk8 = int(kmhsmodem::Mode::apsk8);
constexpr int qpsk4410 = int(kmhsmodem::Mode::qpsk4410);

class KgstvPicture final : public QWidget {
public:
    explicit KgstvPicture(QWidget* parent)
        : QWidget(parent)
    {
        setMinimumSize(160, 120);
        reset();
    }

    void reset()
    {
        image_ = QImage(imageWidth, imageHeight, QImage::Format_RGB888);
        image_.fill(Qt::black);
        update();
    }

    void showImage(QImage image)
    {
        image_ = std::move(image);
        update();
    }

    const QImage& image() const { return image_; }

    void showTile(const ImageMessage& tile)
    {
        constexpr int rowBytes = tileSize * 3;
        for (int row = 0; row < tileSize; ++row) {
            auto* destination = image_.scanLine(tile.y * tileSize + row) + tile.x * rowBytes;
            std::memcpy(destination, tile.rgb.data() + row * rowBytes, rowBytes);
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        QRect destination(QPoint{}, image_.size().scaled(size(), Qt::KeepAspectRatio));
        destination.moveCenter(rect().center());
        painter.drawImage(destination, image_);
    }

private:
    QImage image_;
};

QString modulationName(int mode)
{
    switch (mode) {
    case int(Mode::msk): return QStringLiteral("MSK");
    case int(Mode::fsk4): return QStringLiteral("4L-FSK");
    case apsk8: return QStringLiteral("8APSK.6000bps");
    case qpsk4410: return QStringLiteral("QPSK.4410bps");
    default: return {};
    }
}

class KgstvPage final : public ModePage {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::KgstvPage)

public:
    explicit KgstvPage(QWidget* parent) : ModePage(parent), constellation_(new ConstellationPlot(this))
    {
        constellation_->setObjectName(QStringLiteral("kgstvConstellation"));
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);

        auto* txPanel = new QFrame(this);
        txPanel->setObjectName(QStringLiteral("panel"));
        auto* txLayout = new QVBoxLayout(txPanel);
        auto* txTitle = new QHBoxLayout;
        auto* transmitLabel = new QLabel(txPanel);
        txTitle->addWidget(transmitLabel);
        auto* overlayChoice = new QComboBox(txPanel);
        txTitle->addWidget(overlayChoice);
        txTitle->addStretch();
        auto* txLabel = new QLabel(txPanel);
        txModulation_ = new QComboBox(txPanel);
        txModulation_->setObjectName(QStringLiteral("kgstvTxModulation"));
        for (const int mode : {int(Mode::msk), int(Mode::fsk4), apsk8, qpsk4410}) {
            txModulation_->addItem(modulationName(mode), mode);
        }
        txLabel->setBuddy(txModulation_);
        txTitle->addWidget(txLabel);
        txTitle->addWidget(txModulation_);
        txLayout->addLayout(txTitle);

        auto* txControls = new QHBoxLayout;
        browse_ = new QPushButton(txPanel);
        callsign_ = new QLineEdit(txPanel);
        callsign_->setObjectName(QStringLiteral("kgstvCallsign"));
        callsign_->setMaxLength(wire::maxCallsignBytes);
        send_ = new QPushButton(txPanel);
        send_->setObjectName(QStringLiteral("kgstvSendButton"));
        txControls->addWidget(browse_);
        txControls->addWidget(callsign_, 1);
        txControls->addWidget(send_);
        txLayout->addLayout(txControls);

        auto* txImage = new ImageView;
        txImage->setObjectName(QStringLiteral("kgstvTxPicture"));
        txImage->setAcceptDrops(true);
        txLayout->addWidget(txImage, 1);
        auto* txInfo = new QLabel(txPanel);
        txInfo->setObjectName(QStringLiteral("kgstvTxInfo"));
        txInfo->setTextFormat(Qt::PlainText);
        txInfo->setWordWrap(true);
        txLayout->addWidget(txInfo);
        transmitImage_ = new TxImage(*txImage, *txInfo, *overlayChoice,
                                    QSize(imageWidth, imageHeight),
                                    Qt::KeepAspectRatioByExpanding, this);
        layout->addWidget(txPanel, 1);

        auto* panel = new QFrame(this);
        panel->setObjectName(QStringLiteral("panel"));
        auto* receive = new QVBoxLayout(panel);
        auto* receiveLabel = new QLabel(panel);
        receive->addWidget(receiveLabel);
        auto* controls = new QHBoxLayout;
        auto* rxLabel = new QLabel(panel);
        rxModulation_ = new QComboBox(panel);
        rxModulation_->setObjectName(QStringLiteral("kgstvModulation"));
        rxModulation_->addItem(QString{}, int(Mode::automatic));
        for (const int mode : {int(Mode::msk), int(Mode::fsk4), apsk8, qpsk4410}) {
            rxModulation_->addItem(modulationName(mode), mode);
        }
        rxLabel->setBuddy(rxModulation_);
        controls->addWidget(rxLabel);
        controls->addWidget(rxModulation_);
        controls->addStretch();
        receive->addLayout(controls);

        picture_ = new KgstvPicture(panel);
        picture_->setObjectName(QStringLiteral("kgstvPicture"));
        receive->addWidget(picture_, 1);
        status_ = new QLabel(panel);
        status_->setObjectName(QStringLiteral("kgstvStatus"));
        status_->setTextFormat(Qt::PlainText);
        receive->addWidget(status_);
        layout->addWidget(panel, 1);

        connect(rxModulation_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
            changeModulation(*rxModulation_);
        });
        connect(txModulation_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
            changeModulation(*txModulation_);
        });
        imageTimeout_.setSingleShot(true);
        connect(&imageTimeout_, &QTimer::timeout, this, [this] {
            showJpegProgress([] { return tr("Unvollständig"); });
            clearJpegReception();
        });
        connect(transmitImage_, &TxImage::changed, this, &KgstvPage::updateTransmitControls);
        connect(browse_, &QPushButton::clicked, this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("KG-STV-Sendebild"),
                transmitImage_->sourceFile(), tr("Bilder (*.png *.jpg *.jpeg *.bmp);;Alle Dateien (*)"),
                nullptr, QFileDialog::DontUseNativeDialog);
            if (!path.isEmpty()) {
                transmitImage_->load(path);
            }
        });
        txImage->dropped = [this](const QString& path) {
            if (!transmitting_) {
                transmitImage_->load(path);
            }
        };
        connect(callsign_, &QLineEdit::textChanged, this, [this] { updateTransmitControls(); });
        connect(send_, &QPushButton::clicked, this, [this] {
            if (transmitting_) {
                emit stopRequested();
            } else {
                const auto mode = txModulation_->currentData().toInt();
                emit startRequested(transmitImage_->file(), mode,
                                    isHsmodemMode(mode) ? QString{} : callsign_->text().trimmed());
            }
        });
        setRadioState(false, false);
        retranslateOnLanguageChange(this, [this, transmitLabel, txLabel, txImage, receiveLabel, rxLabel] {
            transmitLabel->setText(tr("Senden"));
            txLabel->setText(tr("TX-&Modulation"));
            browse_->setText(tr("Bild öffnen …"));
            callsign_->setPlaceholderText(tr("Rufzeichen"));
            callsign_->setAccessibleName(tr("Rufzeichen"));
            txImage->setPlaceholder(tr("Bild hier ablegen oder über „Bild öffnen“ auswählen"));
            receiveLabel->setText(tr("Empfang"));
            rxLabel->setText(tr("RX-Mod&ulation"));
            rxModulation_->setItemText(rxModulation_->findData(int(Mode::automatic)), tr("Automatisch"));
            picture_->setAccessibleName(tr("Empfangenes KG-STV-Bild"));
            status_->setText(receiveStatus_());
            updateTransmitControls();
        });
    }

    QWidget* spectrumSidePanel() override { return constellation_; }
    TxImage* transmitImage() override { return transmitImage_; }

    void bindSettings(QSettings& config) override
    {
        callsign_->setText(config.value(settings::kgstvCallsign).toString());
        connect(callsign_, &QLineEdit::textChanged, &config, [&config](const QString& callsign) {
            config.setValue(settings::kgstvCallsign, callsign.trimmed());
        });
        {
            const QSignalBlocker blockTx(txModulation_);
            const QSignalBlocker blockRx(rxModulation_);
            settings::bindChoice(config, *txModulation_, settings::kgstvTxModulation);
            settings::bindChoice(config, *rxModulation_, settings::kgstvRxModulation);
        }
        const bool useTx = isHsmodemMode(txModulation_->currentData().toInt()) &&
                           !isHsmodemMode(rxModulation_->currentData().toInt());
        changeModulation(useTx ? *txModulation_ : *rxModulation_);
    }

    void setRadioState(bool ready, bool transmitting) override
    {
        ready_ = ready;
        transmitting_ = transmitting;
        transmitImage_->setTransmitting(transmitting);
        updateTransmitControls();
    }
    void resetReceive() override
    {
        constellation_->clear();
        imageId_ = 0;
        hsImageId_ = 0;
        clearJpegReception();
        imageTimeout_.stop();
    }

    void receive(const QByteArray& packet) override
    {
        if (isHsmodemMode(receiveMode_)) {
            kmhsmodem::ConstellationPacket iq{};
            if (kmhsmodem::decodeConstellationPacket(packet.constData(), packet.size(), iq)) {
                if (int(iq.mode) == receiveMode_) {
                    constellation_->setPoints(iq.locked, iq.points, kmhsmodem::wire::constellationScale);
                }
            } else {
                receiveJpeg(packet);
            }
            return;
        }
        ImageMessage message;
        if (!decodeImagePacket(packet.constData(), std::size_t(packet.size()), message)) {
            return;
        }
        if (message.imageId != imageId_) {
            // A tile can recover a lost begin packet. Ignore late packets from older images.
            const auto distance = message.imageId - imageId_;
            if (message.type == ImageMessageType::end ||
                (imageId_ && distance >= (std::uint32_t{1} << 31))) {
                return;
            }
            imageId_ = message.imageId;
            seen_.reset();
            completeEnd_ = imageEmitted_ = false;
            picture_->reset();
        }
        const bool ended = message.type == ImageMessageType::end;
        if (message.type == ImageMessageType::tile) {
            picture_->showTile(message);
            seen_.set(message.y * tileColumns + message.x);
        } else if (ended) {
            completeEnd_ = message.complete() && !message.aborted && !message.interrupted;
        }
        if (completeEnd_ && !imageEmitted_ && seen_.all()) {
            imageEmitted_ = true;
            emit imageReceived(picture_->image());
        }

        setReceiveStatus([messageMode = int(message.mode), count = int(seen_.count()),
                          ended, aborted = message.aborted, interrupted = message.interrupted] {
            auto status = tr("%1 · %2 / %3 Kacheln").arg(modulationName(messageMode)).arg(count).arg(tileCount);
            if (ended) {
                status += QStringLiteral(" · ");
                if (aborted) {
                    status += tr("Abgebrochen");
                } else if (interrupted) {
                    status += tr("Unterbrochen");
                } else {
                    status += count == tileCount ? tr("Vollständig") : tr("Unvollständig");
                }
            }
            return status;
        });
    }

private:
    void changeModulation(QComboBox& changed)
    {
        if (changingModulation_) {
            return;
        }
        const QScopedValueRollback<bool> guard(changingModulation_, true);
        const auto rx = rxModulation_->currentData().toInt();
        const auto tx = txModulation_->currentData().toInt();
        if (!isHsmodemMode(rx)) {
            legacyRx_ = rx;
        }
        if (!isHsmodemMode(tx)) {
            legacyTx_ = tx;
        }

        const bool fromRx = &changed == rxModulation_;
        auto& other = fromRx ? *txModulation_ : *rxModulation_;
        const auto selected = fromRx ? rx : tx;
        if (isHsmodemMode(selected)) {
            other.setCurrentIndex(other.findData(selected));
        } else if (isHsmodemMode(other.currentData().toInt())) {
            other.setCurrentIndex(other.findData(fromRx ? legacyTx_ : legacyRx_));
        }

        const auto mode = rxModulation_->currentData().toInt();
        if (mode != receiveMode_) {
            const bool hs = isHsmodemMode(mode);
            const bool wasHs = isHsmodemMode(receiveMode_);
            if (hs != wasHs) {
                ready_ = false;
            }
            if (hs || wasHs) {
                resetReceive();
                setReceiveStatus([] { return tr("Warte auf KG-STV"); });
            }
            receiveMode_ = mode;
            if (hs) {
                constellation_->setModulation(mode == apsk8 ? QStringLiteral("8APSK") : QStringLiteral("QPSK"));
            }
            emit receiveModeRequested(mode);
        }
        updateTransmitControls();
    }

    void setReceiveStatus(UiText status)
    {
        receiveStatus_ = std::move(status);
        status_->setText(receiveStatus_());
    }

    void showJpegProgress(UiText state = {})
    {
        setReceiveStatus([mode = receiveMode_, name = hsFilename_, received = hsChunks_.count(true),
                          total = hsChunks_.size(), state = std::move(state)] {
            auto status = tr("%1 · %2 · %3 / %4 Blöcke").arg(modulationName(mode), name)
                              .arg(received).arg(total);
            if (state) {
                status += QStringLiteral(" · ") + state();
            }
            return status;
        });
    }

    bool showJpeg(int bytes, bool complete)
    {
        QByteArray jpeg = hsJpeg_.left(bytes);
        if (!complete && !jpeg.endsWith("\xff\xd9")) {
            jpeg.append("\xff\xd9", 2);
        }
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "jpeg");
        const auto size = reader.size();
        if (size.isEmpty() || size.width() > 16'384 || size.height() > 16'384 ||
            qint64(size.width()) * size.height() > 40'000'000) {
            return false;
        }
        auto image = reader.read();
        if (image.isNull()) {
            return false;
        }
        picture_->showImage(std::move(image));
        return true;
    }

    void clearJpegReception()
    {
        hsJpeg_.clear();
        hsChunks_.clear();
        hsRestartJpeg_.reset();
        hsRestartPreview_ = {};
        hsDecodedStrips_.clear();
    }

    int jpegChunkAt(int offset) const
    {
        return int(hsBlockStream_ ? kmhsmodem::wire::imageBlockIndex(offset) :
                                   offset / kmhsmodem::imageChunkBytes);
    }

    bool showRestartPreview(int prefixBytes)
    {
        if (!hsRestartJpeg_) {
            hsRestartJpeg_ = readRestartJpeg({hsJpeg_.constData(), std::size_t(prefixBytes)},
                                            int(hsJpeg_.size()));
            if (!hsRestartJpeg_) {
                return false;
            }
            hsDecodedStrips_.resize(hsRestartJpeg_->stripCount());
        }

        const auto& jpeg = *hsRestartJpeg_;
        QPainter painter;
        for (int strip = 0; strip < jpeg.stripCount(); ++strip) {
            if (hsDecodedStrips_.testBit(strip)) {
                continue;
            }
            const auto first = jpegChunkAt(jpeg.offsets[strip]);
            const auto end = jpegChunkAt(jpeg.offsets[strip + 1] - 1);
            int chunk = first;
            while (chunk <= end && hsChunks_.testBit(chunk)) {
                ++chunk;
            }
            if (chunk <= end) {
                continue;
            }

            const auto rows = jpeg.decodeStrip(hsJpeg_, strip);
            if (rows.isNull()) {
                continue;
            }
            if (hsRestartPreview_.isNull()) {
                hsRestartPreview_ = QImage(jpeg.size, QImage::Format_RGB32);
                hsRestartPreview_.fill(Qt::black);
            }
            if (!painter.isActive() && !painter.begin(&hsRestartPreview_)) {
                return true;
            }
            painter.drawImage(0, strip * jpeg.stripHeight, rows);
            hsDecodedStrips_.setBit(strip);
        }
        if (painter.isActive()) {
            painter.end();
            picture_->showImage(hsRestartPreview_);
        }
        return true;
    }

    int jpegPrefixBytes() const
    {
        return int(hsBlockStream_ ? kmhsmodem::wire::imageBlockOffset(hsPrefixBlocks_) :
                                   hsPrefixBlocks_ * kmhsmodem::imageChunkBytes);
    }

    void receiveJpeg(const QByteArray& packet)
    {
        using Type = kmhsmodem::ImageMessageType;
        kmhsmodem::ImageMessage message;
        if (!kmhsmodem::decodeImagePacket(packet.constData(), std::size_t(packet.size()), message) ||
            int(message.mode) != receiveMode_) {
            return;
        }
        if (message.type == Type::begin) {
            const auto distance = message.imageId - hsImageId_;
            if (hsImageId_ && (!distance || distance >= (std::uint32_t{1} << 31))) {
                return;
            }
            hsImageId_ = message.imageId;
            hsFilename_ = QString::fromLatin1(message.payload.data(), int(message.payload.size()));
            clearJpegReception();
            hsJpeg_.resize(int(message.jpegBytes));
            hsBlockStream_ = message.blockStream;
            hsEnded_ = false;
            hsPrefixBlocks_ = 0;
            hsPreviewBytes_ = 0;
            hsChunks_ = QBitArray(hsBlockStream_ ? kmhsmodem::wire::imageBlockCount(message.jpegBytes) :
                                  (message.jpegBytes + kmhsmodem::imageChunkBytes - 1) /
                                    kmhsmodem::imageChunkBytes);
            showJpegProgress();
            // During the acquisition burst the modem may receive the header
            // for ten seconds before the first distinct data block.
            imageTimeout_.start(18'000);
            return;
        }
        if (message.imageId != hsImageId_ || message.blockStream != hsBlockStream_ ||
            int(message.jpegBytes) != hsJpeg_.size()) {
            return;
        }
        if (message.type == Type::end) {
            hsEnded_ = true;
            const int prefixBytes = jpegPrefixBytes();
            if (!showRestartPreview(prefixBytes) && prefixBytes > hsPreviewBytes_) {
                showJpeg(prefixBytes, false);
                hsPreviewBytes_ = prefixBytes;
            }
            showJpegProgress([] { return tr("Unvollständig"); });
            imageTimeout_.start(2000);
            return;
        }

        const auto chunk = jpegChunkAt(int(message.offset));
        auto* destination = hsJpeg_.data() + message.offset;
        const bool replaceBlock = hsChunks_.testBit(chunk);
        if (replaceBlock && std::memcmp(destination, message.payload.data(), message.payload.size()) == 0) {
            return;
        }
        std::memcpy(destination, message.payload.data(), message.payload.size());
        hsChunks_.setBit(chunk);
        if (replaceBlock && hsRestartJpeg_) {
            hsRestartJpeg_.reset();
            hsRestartPreview_ = {};
            hsDecodedStrips_.clear();
        }
        if (hsChunks_.count(true) == hsChunks_.size()) {
            imageTimeout_.stop();
            const auto valid = showJpeg(hsJpeg_.size(), true);
            if (valid) {
                emit imageReceived(picture_->image());
            }
            showJpegProgress([valid] { return valid ? tr("Vollständig") : tr("Ungültiges JPEG"); });
            clearJpegReception();
            return;
        }

        while (hsPrefixBlocks_ < hsChunks_.size() && hsChunks_.testBit(hsPrefixBlocks_)) {
            ++hsPrefixBlocks_;
        }
        const int prefixBytes = jpegPrefixBytes();
        // Without a restart index, preview the consecutive bytes from the
        // beginning. Limit repeated decoding to each additional KiB.
        if (!showRestartPreview(prefixBytes) &&
            (prefixBytes >= hsPreviewBytes_ + 1024 ||
             ((hsEnded_ || replaceBlock) && prefixBytes > int(message.offset)))) {
            showJpeg(prefixBytes, false);
            hsPreviewBytes_ = prefixBytes;
        }
        showJpegProgress(hsEnded_ ? UiText{[] { return tr("Unvollständig"); }} : UiText{});
        imageTimeout_.start(hsEnded_ ? 2000 : 18'000);
    }

    void updateTransmitControls()
    {
        const auto callsign = callsign_->text().trimmed().toUtf8();
        const bool hs = isHsmodemMode(txModulation_->currentData().toInt());
        const bool valid = hs || wire::validCallsign({callsign.constData(), std::size_t(callsign.size())});
        rxModulation_->setEnabled(!transmitting_);
        txModulation_->setEnabled(!transmitting_);
        browse_->setEnabled(!transmitting_);
        callsign_->setEnabled(!transmitting_ && !hs);
        send_->setEnabled(ready_ && (transmitting_ || (transmitImage_->ready() && valid)));
        send_->setText(transmitting_ ? tr("Stopp") : tr("Senden"));
    }

    ConstellationPlot* constellation_;
    QComboBox* txModulation_;
    QPushButton* browse_;
    QLineEdit* callsign_;
    QPushButton* send_;
    TxImage* transmitImage_;
    bool ready_ = false;
    bool transmitting_ = false;
    QComboBox* rxModulation_;
    KgstvPicture* picture_;
    QLabel* status_;
    UiText receiveStatus_ = [] { return tr("Warte auf KG-STV"); };
    std::uint32_t imageId_ = 0;
    std::bitset<tileCount> seen_;
    bool completeEnd_ = false;
    bool imageEmitted_ = false;
    int receiveMode_ = int(Mode::automatic);
    int legacyRx_ = int(Mode::automatic);
    int legacyTx_ = int(Mode::msk);
    bool changingModulation_ = false;
    std::uint32_t hsImageId_ = 0;
    QByteArray hsJpeg_;
    QBitArray hsChunks_;
    QString hsFilename_;
    bool hsBlockStream_ = false;
    bool hsEnded_ = false;
    int hsPrefixBlocks_ = 0;
    int hsPreviewBytes_ = 0;
    std::optional<RestartJpeg> hsRestartJpeg_;
    QImage hsRestartPreview_;
    QBitArray hsDecodedStrips_;
    QTimer imageTimeout_;
};

} // namespace

ModeSpec kgstvMode(int modulation)
{
    WaterfallProfile profile{500, 2500, 250, {{1200, {}}, {1500, {}}, {1800, {}}}, 1200, 1800};
    if (isHsmodemMode(modulation)) {
        const auto low = modulation == apsk8 ? 300 : 177;
        const auto high = modulation == apsk8 ? 2700 : 2823;
        profile = {0, 3000, 500, {{100, QStringLiteral("Pilot"), false}, {low, {}}, {1500, {}}, {high, {}}},
                   low, high};
    }
    return {QStringLiteral("kgstv"), QT_TRANSLATE_NOOP("Modes", "KG-STV"), std::move(profile),
            makeKgstvInterface, [](QWidget* parent) -> ModePage* { return new KgstvPage(parent); },
            [](int mode) {
                if (mode == apsk8) {
                    return QStringLiteral("KG-STV 8APSK");
                }
                if (mode == qpsk4410) {
                    return QStringLiteral("KG-STV QPSK");
                }
                const auto name = modulationName(mode);
                return name.isEmpty() ? QString{} : QStringLiteral("KG-STV ") + name;
            }};
}

} // namespace kmdigi
