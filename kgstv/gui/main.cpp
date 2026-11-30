#include "audio_waterfall.hpp"

#include <KMaudio/KMaudio.hpp>
#include <KMkgstv/KMkgstv.hpp>
#include <KMkgstv/UdpImage.hpp>

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QNetworkDatagram>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QWidget>

#include <bitset>
#include <cstring>
#include <stdexcept>

namespace {

class Picture : public QWidget {
public:
    explicit Picture(QWidget* parent)
        : QWidget(parent),
          image_(kmkgstv::imageWidth, kmkgstv::imageHeight, QImage::Format_RGB888)
    {
        setMinimumSize(image_.size());
        reset();
    }

    void reset()
    {
        image_.fill(Qt::black);
        update();
    }

    void display(const kmkgstv::ImageMessage& message)
    {
        constexpr int rowBytes = kmkgstv::tileSize * 3;
        for (int i = 0; i < kmkgstv::tileSize; ++i) {
            auto* row = image_.scanLine(message.y * kmkgstv::tileSize + i);
            std::memcpy(row + message.x * rowBytes, message.rgb.data() + i * rowBytes, rowBytes);
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter draw(this);
        draw.fillRect(rect(), Qt::black);
        QRect destination(QPoint{}, image_.size().scaled(size(), Qt::KeepAspectRatio));
        destination.moveCenter(rect().center());
        draw.drawImage(destination, image_);
    }

private:
    QImage image_;
};

class TestWindow : public QWidget {
public:
    TestWindow()
    {
        setWindowTitle(tr("KG-STV-Empfang"));
        resize(720, 710);

        auto* layout = new QVBoxLayout(this);
        auto* form = new QFormLayout;
        capture_ = new QComboBox(this);
        auto* devices = new QHBoxLayout;
        devices->addWidget(capture_, 1);
        refresh_ = new QPushButton(tr("Aktualisieren"), this);
        devices->addWidget(refresh_);
        form->addRow(tr("Audioeingang"), devices);
        mode_ = new QComboBox(this);
        mode_->addItem(tr("Automatisch"), static_cast<int>(kmkgstv::Mode::automatic));
        mode_->addItem(tr("MSK"), static_cast<int>(kmkgstv::Mode::msk));
        mode_->addItem(tr("4L-FSK"), static_cast<int>(kmkgstv::Mode::fsk4));
        form->addRow(tr("Modulation"), mode_);
        layout->addLayout(form);

        layout->addWidget(new QLabel(tr("Audio-Wasserfall"), this));
        waterfall_ = new AudioWaterfall(this);
        layout->addWidget(waterfall_);

        picture_ = new Picture(this);
        layout->addWidget(picture_, 1);
        auto* footer = new QHBoxLayout;
        status_ = new QLabel(this);
        status_->setWordWrap(true);
        status_->setTextFormat(Qt::PlainText);
        footer->addWidget(status_, 1);
        toggle_ = new QPushButton(tr("Start"), this);
        footer->addWidget(toggle_);
        layout->addLayout(footer);

        connect(refresh_, &QPushButton::clicked, this, [this] { refreshDevices(); });
        connect(toggle_, &QPushButton::clicked, this, [this] {
            if (active_) {
                stop();
                status_->setText(tr("Gestoppt"));
            } else {
                start();
            }
        });
        captureAudio_.setObjectName(QStringLiteral("captureAudio"));
        connect(&captureAudio_, &QUdpSocket::readyRead, this, [this] { readAudio(); });
        connect(&images_, &QUdpSocket::readyRead, this, [this] { readImages(); });
        connect(&monitor_, &QTimer::timeout, this, [this] {
            if (audio_.isRunning() && decoder_.isRunning()) {
                return;
            }
            auto error = audio_.isRunning() ? decoder_.lastError() : audio_.lastError();
            stop();
            status_->setText(error.empty() ? tr("Empfangsthread wurde beendet")
                                          : QString::fromStdString(error));
        });

        refreshDevices();
    }

    ~TestWindow() override { stop(); }

private:
    void refreshDevices()
    {
        const auto previous = capture_->currentText();
        capture_->clear();
        capture_->addItem(tr("Systemstandard"), kmaudio::AudioInterface::defaultDevice);
        try {
            for (const auto& device : audio_.devices().capture) {
                capture_->addItem(QString::fromStdString(device.name), device.id);
            }
            const auto selected = capture_->findText(previous);
            if (selected >= 0) {
                capture_->setCurrentIndex(selected);
            }
            status_->setText(tr("Bereit"));
        } catch (const std::exception& error) {
            status_->setText(QString::fromUtf8(error.what()));
        }
    }

    void start()
    {
        try {
            constexpr auto capturePort = kmkgstv::KgstvInterface::defaultCapturePort;
            constexpr auto imagePort = kmkgstv::KgstvInterface::defaultImagePort;
            if (!images_.bind(QHostAddress::LocalHost, imagePort, QUdpSocket::DontShareAddress)) {
                throw std::runtime_error(images_.errorString().toStdString());
            }
            decoder_.setUdpPorts(capturePort, imagePort);
            decoder_.setMode(static_cast<kmkgstv::Mode>(mode_->currentData().toInt()));
            decoder_.setEnabled(true);
            // Let the operating system select the input port while the decoder keeps its usual port.
            if (!captureAudio_.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)) {
                throw std::runtime_error(captureAudio_.errorString().toStdString());
            }
            audio_.setDevices(capture_->currentData().toInt(), kmaudio::AudioInterface::disabledDevice);
            const auto audioPort = captureAudio_.localPort();
            const auto playbackPort = kmaudio::AudioInterface::defaultPlaybackPort;
            // KMaudio still requires distinct ports with playback disabled.
            audio_.setUdpPorts(audioPort, audioPort == playbackPort ? capturePort : playbackPort);
            audio_.start();
            imageId_ = 0;
            seen_.reset();
            picture_->reset();
            waterfall_->reset();
            active_ = true;
            capture_->setEnabled(false);
            refresh_->setEnabled(false);
            mode_->setEnabled(false);
            toggle_->setText(tr("Stopp"));
            status_->setText(tr("Warte auf KG-STV"));
            monitor_.start(500);
        } catch (const std::exception& error) {
            stop();
            status_->setText(QString::fromUtf8(error.what()));
        }
    }

    void stop()
    {
        monitor_.stop();
        audio_.stop();
        captureAudio_.close();
        decoder_.stop();
        images_.close();
        active_ = false;
        capture_->setEnabled(true);
        refresh_->setEnabled(true);
        mode_->setEnabled(true);
        toggle_->setText(tr("Start"));
    }

    void readAudio()
    {
        constexpr int maxPcmBytes = 1200; // 600 little-endian 16-bit samples
        while (captureAudio_.hasPendingDatagrams()) {
            const auto pcm = captureAudio_.receiveDatagram(maxPcmBytes + 1).data();
            if (pcm.isEmpty() || pcm.size() > maxPcmBytes || pcm.size() % 2 != 0) {
                continue;
            }
            if (captureAudio_.writeDatagram(pcm, QHostAddress::LocalHost,
                                            kmkgstv::KgstvInterface::defaultCapturePort) < 0) {
                const auto error = captureAudio_.errorString();
                stop();
                status_->setText(tr("UDP-Audio konnte nicht weitergeleitet werden (%1)").arg(error));
                return;
            }
            waterfall_->append(pcm);
        }
    }

    void readImages()
    {
        while (images_.hasPendingDatagrams()) {
            const auto received = images_.receiveDatagram(kmkgstv::maxImageDatagramBytes + 1);
            const auto bytes = received.data();
            kmkgstv::ImageMessage message;
            if (!kmkgstv::parseImageDatagram(bytes.constData(), bytes.size(), message)) {
                continue;
            }
            if (message.imageId != imageId_) {
                // New tiles can recover from a lost begin datagram. Ignore older images.
                const auto distance = message.imageId - imageId_;
                if (message.type == kmkgstv::ImageMessageType::end ||
                    (imageId_ != 0 && distance >= (std::uint32_t{1} << 31))) {
                    continue;
                }
                imageId_ = message.imageId;
                seen_.reset();
                picture_->reset();
            }
            const auto modulation = message.mode == kmkgstv::Mode::msk ? tr("MSK") : tr("4L-FSK");
            if (message.type == kmkgstv::ImageMessageType::tile) {
                picture_->display(message);
                seen_.set(message.y * kmkgstv::tileColumns + message.x);
            }
            const auto progress = tr("%1 · %2 / %3 Kacheln")
                .arg(modulation).arg(static_cast<int>(seen_.count())).arg(kmkgstv::tileCount);
            if (message.type == kmkgstv::ImageMessageType::end) {
                const auto end = message.aborted ? tr("Abgebrochen")
                    : message.interrupted ? tr("Unterbrochen") : tr("Übertragung beendet");
                status_->setText(tr("%1 · %2").arg(progress, end));
            } else {
                status_->setText(progress);
            }
        }
    }

    kmaudio::AudioInterface audio_;
    kmkgstv::KgstvInterface decoder_;
    QUdpSocket images_;
    QUdpSocket captureAudio_{this};
    QTimer monitor_;
    QComboBox* capture_ = nullptr;
    QComboBox* mode_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QPushButton* toggle_ = nullptr;
    QLabel* status_ = nullptr;
    Picture* picture_ = nullptr;
    AudioWaterfall* waterfall_ = nullptr;
    std::uint32_t imageId_ = 0;
    std::bitset<kmkgstv::tileCount> seen_;
    bool active_ = false;
};

} // namespace

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    TestWindow window;
    window.show();
    return application.exec();
}
