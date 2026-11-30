#include <KMaudio/KMaudio.hpp>

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QNetworkDatagram>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QUdpSocket>
#include <QWidget>

#include <exception>

namespace {

using kmaudio::AudioInterface;

class Window : public QWidget {
public:
    Window()
    {
        setWindowTitle(tr("KMaudio Loopback"));
        setMinimumWidth(460);
        capturePort_.setRange(1, 65535);
        playbackPort_.setRange(1, 65535);
        capturePort_.setValue(AudioInterface::defaultCapturePort);
        playbackPort_.setValue(AudioInterface::defaultPlaybackPort);
        toggle_.setText(tr("Start"));
        refresh_.setText(tr("Geräte aktualisieren"));
        status_.setWordWrap(true);

        auto* form = new QFormLayout(this);
        form->addRow(tr("Aufnahme"), &capture_);
        form->addRow(tr("Wiedergabe"), &playback_);
        form->addRow(tr("UDP-Aufnahmeport"), &capturePort_);
        form->addRow(tr("UDP-Wiedergabeport"), &playbackPort_);
        auto* buttons = new QHBoxLayout;
        buttons->addWidget(&toggle_);
        buttons->addWidget(&refresh_);
        form->addRow(buttons);
        form->addRow(&status_);

        connect(&refresh_, &QPushButton::clicked, this, [this] { refresh(); });
        connect(&toggle_, &QPushButton::clicked, this, [this] {
            if (relay_.state() == QAbstractSocket::BoundState) {
                stop();
            } else {
                start();
            }
        });
        connect(&relay_, &QUdpSocket::readyRead, this, [this] {
            const QHostAddress loopback = QHostAddress::LocalHost;
            while (relay_.hasPendingDatagrams()) {
                const auto datagram = relay_.receiveDatagram();
                relay_.writeDatagram(datagram.data(), loopback, playbackPort_.value());
            }
        });
        connect(&monitor_, &QTimer::timeout, this, [this] {
            if (relay_.state() == QAbstractSocket::BoundState && !audio_.isRunning()) {
                const auto error = QString::fromStdString(audio_.lastError());
                stop();
                status_.setText(error.isEmpty() ? tr("Audiothread beendet.") : error);
            }
        });
        monitor_.start(250);
        refresh();
    }

private:
    void populate(QComboBox& combo, const std::vector<kmaudio::Device>& devices)
    {
        const int previous = combo.currentData().toInt();
        combo.clear();
        if (devices.empty()) {
            return;
        }
        combo.addItem(tr("Systemstandard"), AudioInterface::defaultDevice);
        for (const auto& device : devices) {
            auto text = QString::fromStdString(device.name);
            if (device.isDefault) {
                text += tr(" (Standard)");
            }
            combo.addItem(text, device.id);
        }
        combo.setCurrentIndex(qMax(0, combo.findData(previous)));
    }

    void refresh()
    {
        try {
            const auto devices = audio_.devices();
            populate(capture_, devices.capture);
            populate(playback_, devices.playback);
            const auto available = !devices.capture.empty() && !devices.playback.empty();
            toggle_.setEnabled(available);
            status_.setText(available ? tr("Bereit.") : tr("Aufnahme- oder Wiedergabegerät fehlt."));
        } catch (const std::exception& error) {
            toggle_.setEnabled(false);
            status_.setText(QString::fromUtf8(error.what()));
        }
    }

    void start()
    {
        try {
            audio_.setDevices(capture_.currentData().toInt(), playback_.currentData().toInt());
            audio_.setUdpPorts(capturePort_.value(), playbackPort_.value());
            if (!relay_.bind(QHostAddress::LocalHost, capturePort_.value(), QUdpSocket::DontShareAddress)) {
                const auto reason = relay_.errorString();
                relay_.close();
                status_.setText(tr("Aufnahmeport %1 konnte nicht geöffnet werden. %2")
                                    .arg(capturePort_.value()).arg(reason));
                return;
            }
            audio_.start();
            setActive(true);
            status_.setText(tr("Loopback läuft."));
        } catch (const std::exception& error) {
            relay_.close();
            status_.setText(QString::fromUtf8(error.what()));
        }
    }

    void stop()
    {
        audio_.stop();
        relay_.close();
        setActive(false);
        status_.setText(tr("Gestoppt."));
    }

    void setActive(bool active)
    {
        toggle_.setText(active ? tr("Stopp") : tr("Start"));
        capture_.setEnabled(!active);
        playback_.setEnabled(!active);
        capturePort_.setEnabled(!active);
        playbackPort_.setEnabled(!active);
        refresh_.setEnabled(!active);
    }

    AudioInterface audio_;
    QUdpSocket relay_;
    QTimer monitor_;
    QComboBox capture_;
    QComboBox playback_;
    QSpinBox capturePort_;
    QSpinBox playbackPort_;
    QPushButton toggle_;
    QPushButton refresh_;
    QLabel status_;
};

} // namespace

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    Window window;
    window.show();
    return application.exec();
}
