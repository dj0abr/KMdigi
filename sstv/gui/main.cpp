#include <KMaudio/KMaudio.hpp>
#include <KMsstv/KMsstv.hpp>
#include <KMsstv/UdpImage.hpp>

#include <QApplication>
#include <QBitArray>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkDatagram>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <exception>
#include <stdexcept>

namespace {

using kmsstv::ImageMessage;
using kmsstv::ImageMessageType;
using kmsstv::Mode;
using kmsstv::SstvInterface;
using kmaudio::AudioInterface;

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

std::filesystem::path nativePath(const QString& name)
{
#ifdef _WIN32
    return std::filesystem::path(name.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(name).constData());
#endif
}

void addDevices(QComboBox& box, const std::vector<kmaudio::Device>& devices)
{
    box.clear();
    box.addItem(QStringLiteral("Systemstandard"), AudioInterface::defaultDevice);
    for (const auto& device : devices) {
        const auto name = QString::fromUtf8(device.name.c_str());
        box.addItem(device.isDefault ? name + QStringLiteral(" (Standard)") : name, device.id);
    }
    box.addItem(QStringLiteral("Deaktiviert"), AudioInterface::disabledDevice);
}

class Window final : public QWidget {
public:
    Window()
    {
        setWindowTitle(QStringLiteral("KMsstv · SSTV-Test"));
        auto* main = new QVBoxLayout(this);
        auto* form = new QFormLayout;
        form->addRow(QStringLiteral("Audioeingang"), &input_);
        form->addRow(QStringLiteral("Audioausgang"), &output_);
        form->addRow(QStringLiteral("Sendemodus"), &mode_);
        file_.setPlaceholderText(QStringLiteral("Pfad zu PNG, JPEG oder BMP"));
        auto* fileRow = new QHBoxLayout;
        auto* browse = new QPushButton(QStringLiteral("Auswählen …"));
        fileRow->addWidget(&file_, 1);
        fileRow->addWidget(browse);
        form->addRow(QStringLiteral("Bilddatei"), fileRow);
        main->addLayout(form);

        auto* controls = new QHBoxLayout;
        controls->addWidget(&startAudio_);
        controls->addWidget(&enable_);
        controls->addStretch();
        controls->addWidget(&startTx_);
        controls->addWidget(&stopTx_);
        main->addLayout(controls);
        main->addWidget(&status_);

        received_.setFixedSize(480, 384);
        main->addWidget(&received_, 0, Qt::AlignHCenter);
        main->addWidget(&rxStatus_);

        for (const auto mode : {Mode::martin1, Mode::martin2, Mode::scottie1, Mode::scottie2}) {
            mode_.addItem(modeName(mode), static_cast<int>(mode));
        }
        enable_.setChecked(true);
        image_.fill(Qt::black);
        showImage();

        connect(browse, &QPushButton::clicked, this, [this] {
            const auto file = QFileDialog::getOpenFileName(this, QStringLiteral("SSTV-Bild auswählen"),
                file_.text(), QStringLiteral("Bilddateien (*.png *.jpg *.jpeg *.bmp);;Alle Dateien (*)"));
            if (!file.isEmpty()) {
                file_.setText(file);
            }
        });
        connect(&startAudio_, &QPushButton::clicked, this, [this] {
            if (audio_.isRunning()) {
                stopAudio();
                status_.setText(QStringLiteral("Audio und SSTV gestoppt"));
            } else {
                startAudio();
            }
            updateControls();
        });
        connect(&enable_, &QCheckBox::toggled, this, [this](bool enabled) {
            if (audio_.isRunning()) {
                try {
                    sstv_.setEnabled(enabled);
                    if (!enabled) {
                        wasTransmitting_ = false;
                    }
                    status_.setText(enabled ? QStringLiteral("Audio und SSTV aktiv")
                                            : QStringLiteral("Audio aktiv, SSTV deaktiviert"));
                } catch (const std::exception& error) {
                    showError(error.what());
                    const QSignalBlocker blocker(&enable_);
                    enable_.setChecked(false);
                }
            }
            updateControls();
        });
        connect(&startTx_, &QPushButton::clicked, this, [this] {
            try {
                sstv_.setImageFile(nativePath(file_.text()));
                sstv_.setTxMode(static_cast<Mode>(mode_.currentData().toInt()));
                sstv_.startTransmission();
                wasTransmitting_ = true;
                status_.setText(QStringLiteral("Sende %1 …").arg(mode_.currentText()));
            } catch (const std::exception& error) {
                showError(error.what());
            }
            updateControls();
        });
        connect(&stopTx_, &QPushButton::clicked, this, [this] {
            sstv_.stopTransmission();
            wasTransmitting_ = false;
            status_.setText(QStringLiteral("Senden gestoppt · Empfang aktiv"));
            updateControls();
        });
        connect(&imageSocket_, &QUdpSocket::readyRead, this, [this] { receiveImages(); });
        connect(&monitor_, &QTimer::timeout, this, [this] { monitorWorkers(); });
        connect(&file_, &QLineEdit::textChanged, this, [this] { updateControls(); });

        try {
            const auto devices = audio_.devices();
            addDevices(input_, devices.capture);
            addDevices(output_, devices.playback);
        } catch (const std::exception& error) {
            addDevices(input_, {});
            addDevices(output_, {});
            showError(error.what());
        }
        monitor_.start(100);
        updateControls();
    }

    ~Window() override { stopAudio(); }

private:
    void startAudio()
    {
        try {
            if (!imageSocket_.bind(QHostAddress::LocalHost, SstvInterface::defaultImagePort,
                                   QUdpSocket::DontShareAddress)) {
                throw std::runtime_error(imageSocket_.errorString().toStdString());
            }
            audio_.setDevices(input_.currentData().toInt(), output_.currentData().toInt());
            sstv_.setImageUdpPort(SstvInterface::defaultImagePort);
            sstv_.setEnabled(enable_.isChecked());
            audio_.start();
            audioStarted_ = true;
            status_.setText(enable_.isChecked() ? QStringLiteral("Audio und SSTV aktiv")
                                                : QStringLiteral("Audio aktiv, SSTV deaktiviert"));
        } catch (const std::exception& error) {
            stopAudio();
            showError(error.what());
        }
    }

    void stopAudio()
    {
        wasTransmitting_ = false;
        audioStarted_ = false;
        sstv_.stop();
        audio_.stop();
        imageSocket_.close();
    }

    void monitorWorkers()
    {
        if (audioStarted_ && !audio_.isRunning()) {
            const auto error = audio_.lastError();
            stopAudio();
            showError(error.c_str());
        } else if (audioStarted_ && enable_.isChecked() && !sstv_.isRunning()) {
            const auto error = sstv_.lastError();
            sstv_.stop();
            wasTransmitting_ = false;
            const QSignalBlocker blocker(&enable_);
            enable_.setChecked(false);
            showError(error.c_str());
        } else if (wasTransmitting_ && !sstv_.isTransmitting()) {
            wasTransmitting_ = false;
            if (sstv_.isRunning()) {
                status_.setText(QStringLiteral("Sendung beendet · Empfang aktiv"));
            }
        }
        updateControls();
    }

    void updateControls()
    {
        const bool running = audio_.isRunning();
        const bool transmitting = sstv_.isTransmitting();
        input_.setEnabled(!running);
        output_.setEnabled(!running);
        mode_.setEnabled(!transmitting);
        startAudio_.setText(running ? QStringLiteral("Audio stoppen") : QStringLiteral("Audio starten"));
        startTx_.setEnabled(sstv_.isRunning() && !transmitting && !file_.text().trimmed().isEmpty());
        stopTx_.setEnabled(transmitting);
    }

    void showError(const char* message)
    {
        status_.setText(QStringLiteral("Fehler · %1").arg(QString::fromUtf8(message)));
    }

    void showImage()
    {
        received_.setPixmap(QPixmap::fromImage(image_).scaled(received_.size(), Qt::KeepAspectRatio,
                                                             Qt::FastTransformation));
    }

    void receiveImages()
    {
        bool redraw = false;
        while (imageSocket_.hasPendingDatagrams()) {
            const auto packet = imageSocket_.receiveDatagram(kmsstv::maxImageDatagramBytes + 1).data();
            ImageMessage message;
            if (!kmsstv::decodeImageDatagram(packet.constData(), std::size_t(packet.size()), message) ||
                message.imageId < rxId_) {
                continue;
            }
            if (message.imageId != rxId_) {
                rxId_ = message.imageId;
                image_.fill(Qt::black);
                rows_.fill(false);
                ended_ = false;
                complete_ = false;
                redraw = true;
            }
            if (message.type == ImageMessageType::line) {
                std::copy(message.rgb.begin(), message.rgb.end(), image_.scanLine(message.row));
                rows_.setBit(message.row);
                redraw = true;
            } else if (message.type == ImageMessageType::end) {
                ended_ = true;
                complete_ = message.complete;
            }

            auto progress = QStringLiteral("%1 · %2 / %3 Zeilen")
                .arg(modeName(message.mode)).arg(rows_.count(true)).arg(kmsstv::imageHeight);
            if (ended_) {
                progress += complete_ && rows_.count(true) == kmsstv::imageHeight
                    ? QStringLiteral(" · Abgeschlossen") : QStringLiteral(" · Unvollständig");
            } else if (message.partial) {
                progress += QStringLiteral(" · Teilempfang");
            }
            rxStatus_.setText(progress);
        }
        if (redraw) {
            showImage();
        }
    }

    AudioInterface audio_;
    SstvInterface sstv_;
    QUdpSocket imageSocket_;
    QTimer monitor_;
    QComboBox input_;
    QComboBox output_;
    QComboBox mode_;
    QLineEdit file_;
    QCheckBox enable_{QStringLiteral("SSTV aktiv")};
    QPushButton startAudio_;
    QPushButton startTx_{QStringLiteral("Senden")};
    QPushButton stopTx_{QStringLiteral("Senden stoppen")};
    QLabel received_;
    QLabel status_{QStringLiteral("Audio gestoppt")};
    QLabel rxStatus_{QStringLiteral("Noch kein Bild empfangen")};
    QImage image_{kmsstv::imageWidth, kmsstv::imageHeight, QImage::Format_RGB888};
    QBitArray rows_{kmsstv::imageHeight};
    std::uint64_t rxId_ = 0;
    bool ended_ = false;
    bool complete_ = false;
    bool audioStarted_ = false;
    bool wasTransmitting_ = false;
};

} // namespace

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    Window window;
    window.show();
    return application.exec();
}
