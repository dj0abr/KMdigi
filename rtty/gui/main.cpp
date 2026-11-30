#include <KMaudio/KMaudio.hpp>
#include <KMrtty/KMrtty.hpp>

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QLabel>
#include <QNetworkDatagram>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <exception>

namespace {

using Rtty = kmrtty::RttyInterface;
using Audio = kmaudio::AudioInterface;

void listDevices(QComboBox& combo, const std::vector<kmaudio::Device>& devices)
{
    combo.addItem(QStringLiteral("Systemstandard"), Audio::defaultDevice);
    for (const auto& device : devices) {
        combo.addItem(QString::fromUtf8(device.name.c_str()), device.id);
    }
}

class Window : public QWidget {
public:
    Window()
    {
        setWindowTitle(QStringLiteral("KMrtty – UDP-Test"));
        resize(640, 490);

        auto* layout = new QVBoxLayout(this);
        auto* devices = new QFormLayout;
        devices->addRow(QStringLiteral("Audioeingang"), &capture_);
        devices->addRow(QStringLiteral("Audioausgang"), &playback_);
        layout->addLayout(devices);

        auto* controls = new QHBoxLayout;
        controls->addWidget(&start_);
        controls->addWidget(&stop_);
        controls->addWidget(&status_, 1);
        layout->addLayout(controls);

        layout->addWidget(new QLabel(QStringLiteral("Empfangener Text")));
        layout->addWidget(&received_, 2);
        layout->addWidget(new QLabel(QStringLiteral("Sendetext · Eingabe wird sofort gesendet")));
        layout->addWidget(&transmit_, 1);

        received_.setReadOnly(true);
        received_.setMaximumBlockCount(2000);
        status_.setWordWrap(true);
        setRunning(false);
        try {
            const auto devices = audio_.devices();
            listDevices(capture_, devices.capture);
            listDevices(playback_, devices.playback);
        } catch (const std::exception& error) {
            listDevices(capture_, {});
            listDevices(playback_, {});
            status_.setText(QString::fromUtf8(error.what()));
        }

        connect(&start_, &QPushButton::clicked, this, [this] { start(); });
        connect(&stop_, &QPushButton::clicked, this, [this] { stop(); });
        connect(&rxText_, &QUdpSocket::readyRead, this, [this] { receiveText(); });
        connect(transmit_.document(), &QTextDocument::contentsChange, this,
                [this](int position, int, int added) { sendText(position, added); });
        connect(&health_, &QTimer::timeout, this, [this] {
            if (!audio_.isRunning() || !rtty_.isRunning()) {
                const auto error = rtty_.isRunning() ? audio_.lastError() : rtty_.lastError();
                stop();
                status_.setText(error.empty() ? QStringLiteral("Audio oder RTTY beendet.")
                                              : QString::fromStdString(error));
            }
        });
    }

    ~Window() override { stop(); }

private:
    void setRunning(bool running)
    {
        capture_.setEnabled(!running);
        playback_.setEnabled(!running);
        start_.setEnabled(!running);
        stop_.setEnabled(running);
        transmit_.setReadOnly(!running);
    }

    void start()
    {
        if (!rxText_.bind(QHostAddress::LocalHost, Rtty::defaultRxTextPort,
                          QUdpSocket::DontShareAddress)) {
            status_.setText(QStringLiteral("UDP-Empfang: %1").arg(rxText_.errorString()));
            return;
        }

        try {
            rtty_.setUdpPorts(Rtty::defaultRxAudioPort, Rtty::defaultTxAudioPort,
                              Rtty::defaultTxTextPort, Rtty::defaultRxTextPort);
            rtty_.setEnabled(true);
            audio_.setUdpPorts(Rtty::defaultRxAudioPort, Rtty::defaultTxAudioPort);
            audio_.setDevices(capture_.currentData().toInt(), playback_.currentData().toInt());
            audio_.start();
        } catch (const std::exception& error) {
            stop();
            status_.setText(QString::fromUtf8(error.what()));
            return;
        }

        previousCr_ = false;
        setRunning(true);
        health_.start(250);
        status_.setText(QStringLiteral("Senden und Empfangen aktiv"));
        transmit_.setFocus();
    }

    void stop()
    {
        health_.stop();
        rtty_.setEnabled(false);
        audio_.stop();
        rxText_.close();
        txText_.close();
        setRunning(false);
        status_.setText(QStringLiteral("Gestoppt"));
    }

    void receiveText()
    {
        QString display;
        while (rxText_.hasPendingDatagrams()) {
            const auto text = QString::fromUtf8(rxText_.receiveDatagram().data());
            for (const auto character : text) {
                if (character == QLatin1Char('\r')) {
                    display += QLatin1Char('\n');
                } else if (character != QLatin1Char('\n') || !previousCr_) {
                    display += character;
                }
                previousCr_ = character == QLatin1Char('\r');
            }
        }
        if (!display.isEmpty()) {
            received_.moveCursor(QTextCursor::End);
            received_.insertPlainText(display);
            received_.ensureCursorVisible();
        }
    }

    void sendText(int position, int added)
    {
        if (!rtty_.isRunning() || added <= 0) {
            return;
        }
        QTextCursor inserted(transmit_.document());
        inserted.setPosition(position);
        inserted.setPosition(std::min(position + added, transmit_.document()->characterCount() - 1),
                             QTextCursor::KeepAnchor);
        const auto text = inserted.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'))
                              .toUtf8();
        const auto size = static_cast<int>(text.size());
        for (int start = 0; start < size;) {
            int end = std::min(start + Rtty::maxTextDatagramBytes, size);
            while (end < size && (static_cast<unsigned char>(text.at(end)) & 0xc0) == 0x80) {
                --end;
            }
            if (txText_.writeDatagram(text.constData() + start, end - start, QHostAddress::LocalHost,
                                     Rtty::defaultTxTextPort) < 0) {
                status_.setText(QStringLiteral("UDP-Senden: %1").arg(txText_.errorString()));
                break;
            }
            start = end;
        }
    }

    Audio audio_;
    Rtty rtty_;
    QUdpSocket rxText_;
    QUdpSocket txText_;
    QComboBox capture_;
    QComboBox playback_;
    QPlainTextEdit received_;
    QPlainTextEdit transmit_;
    QPushButton start_{QStringLiteral("Start")};
    QPushButton stop_{QStringLiteral("Stopp")};
    QLabel status_;
    QTimer health_;
    bool previousCr_ = false;
};

} // namespace

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    Window window;
    window.show();
    return application.exec();
}
