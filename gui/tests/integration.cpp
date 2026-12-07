#include "hsmodem_jpeg.hpp"
#include "image_view.hpp"
#include "language.hpp"
#include "modes.hpp"
#include "radio.hpp"
#include "settings.hpp"
#include "window.hpp"

#include <KMaudio/SpectrumPacket.hpp>
#include <KMhsmodem/ImagePacket.hpp>
#include <KMkgstv/ImagePacket.hpp>
#include <KMkgstv/KMkgstv.hpp>
#include <KMmmbake/MmBakeProtocol.hpp>
#include <KMpskbake/PskBakeProtocol.hpp>
#include <KMrtty/KMrtty.hpp>
#include <KMsstv/ImagePacket.hpp>
#include <KMsstv/KMsstv.hpp>
#include <KMwaterfalltext/WaterfallTextProtocol.hpp>
#include <lwkit/ModuleEvent.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDataStream>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QScrollBar>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>
#include <QTranslator>
#include <QUrl>
#include <QtEndian>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

using namespace kmdigi;

namespace {

bool bindLoopback(QUdpSocket& socket)
{
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (!socket.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)) {
            return false;
        }
        if (socket.localPort() < kmaudio::wire::defaultCapturePort ||
            socket.localPort() > kmmmbake::wire::guiPort) {
            return true;
        }
        socket.close();
    }
    return false;
}

quint16 reserveModemAudioPort()
{
    QUdpSocket socket;
    return bindLoopback(socket) ? socket.localPort() : 0;
}

void disableAudioForLayoutTest()
{
    QSettings config;
    config.setValue(settings::audioCapture, disabledDeviceKey);
    config.setValue(settings::audioPlayback, disabledDeviceKey);
}

class Integration final : public QObject {
    Q_OBJECT

private slots:
    void audioUdpControl();
    void rttyUdpControl();
    void sstvUdpControl();
    void kgstvUdpControl();
    void kgstvPicture();
    void hsmodemPicture();
    void hsmodemRestartPreview();
    void modemHandover();
    void waterfallText();
    void workspace();
    void aboutDialog();
    void ftWorkspace();
    void ftTransmitWithoutArming();
    void languageSelection();
    void mmBakeDatagrams();
    void preferences();
    void waterfallRanges();
    void playbackLevelLimits();
    void sstvPreviewAndReceiveEnd();
    void receivedImages();
    void textOverlay();
    void overlayPresets();
    void savedHsmodemAudioStartup();
    void replayWavWithoutAudioDevices();
    void liveAudio();
    void liveWaterfallId();
    void liveRxGain();
    void recordOpenedFolder(const QUrl& url) { openedFolder_ = url; }

private:
    QUrl openedFolder_;
};

void Integration::audioUdpControl()
{
    using namespace kmaudio::wire;
    QUdpSocket client;
    QVERIFY(client.bind(QHostAddress::LocalHost, guiPort, QUdpSocket::DontShareAddress));

    kmaudio::AudioInterface module;
    module.startUdpControl();
    kmaudio::AudioInterface duplicate;
    QVERIFY_EXCEPTION_THROWN(duplicate.startUdpControl(), std::runtime_error);

    QUdpSocket stray;
    QVERIFY(bindLoopback(stray));
    const QByteArray wrongSource("KMA1 99 STOP");
    QCOMPARE(stray.writeDatagram(wrongSource, QHostAddress::LocalHost, controlPort),
             qint64(wrongSource.size()));
    QVERIFY(!client.waitForReadyRead(100));

    const auto exchange = [&](const QByteArray& request) -> QByteArray {
        if (client.writeDatagram(request, QHostAddress::LocalHost, controlPort) < 0 ||
            (!client.hasPendingDatagrams() && !client.waitForReadyRead(3000))) {
            return {};
        }
        const auto response = client.receiveDatagram();
        if (response.senderAddress() != QHostAddress::LocalHost || response.senderPort() != controlPort) {
            return {};
        }
        return response.data();
    };
    QCOMPARE(exchange("KMA1 1 CHECK 0 -1"), QByteArray("KMA1 1 OK"));
    const QByteArray invalidStart("KMA1 2 START -1 -1 47120 47121 1 0 0 100");
    const auto invalid = exchange(invalidStart);
    QVERIFY(invalid.startsWith("KMA1 2 ERR\n"));
    QCOMPARE(exchange(invalidStart), invalid);
    QVERIFY(exchange("KMA1 3 START 0 -1 47127 47121 1 0 0 100").startsWith("KMA1 3 ERR\n"));
    QVERIFY(exchange("KMA1 4 MODE 0 1").startsWith("KMA1 4 ERR\n"));
    QCOMPARE(exchange("KMA1 5 STOP"), QByteArray("KMA1 5 OK"));
    QCOMPARE(exchange("KMA1 6 CHECK -1 0"), QByteArray("KMA1 6 OK"));
    QVERIFY(exchange("KMA1 7 SPECTRUM 2 2").startsWith("KMA1 7 ERR\n"));
    QVERIFY(exchange("KMA1 8 SPECTRUM 2 0").startsWith("KMA1 8 ERR\nStart audio"));
    QCOMPARE(exchange("KMA1 9 LEVEL 220"), QByteArray("KMA1 9 OK"));
    QVERIFY(exchange("KMA1 10 LEVEL 251").startsWith("KMA1 10 ERR\n"));
    QVERIFY(exchange("KMA1 11 GAIN 220").startsWith("KMA1 11 ERR\n"));
}

void Integration::rttyUdpControl()
{
    using namespace kmrtty::wire;
    QUdpSocket client;
    QVERIFY(client.bind(QHostAddress::LocalHost, guiPort, QUdpSocket::DontShareAddress));

    kmrtty::RttyInterface worker;
    worker.startUdpControl();
    kmrtty::RttyInterface duplicate;
    QVERIFY_EXCEPTION_THROWN(duplicate.startUdpControl(), std::runtime_error);

    QUdpSocket stray;
    QVERIFY(bindLoopback(stray));
    const QByteArray wrongSource("KMR1 99 DISABLE");
    QCOMPARE(stray.writeDatagram(wrongSource, QHostAddress::LocalHost, controlPort),
             qint64(wrongSource.size()));
    QVERIFY(!client.waitForReadyRead(100));

    bool readyReceived = false;
    const auto exchange = [&](const QByteArray& request) -> QByteArray {
        if (client.writeDatagram(request, QHostAddress::LocalHost, controlPort) != request.size()) {
            return {};
        }
        while (client.hasPendingDatagrams() || client.waitForReadyRead(1000)) {
            const auto packet = client.receiveDatagram();
            if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != controlPort) {
                return {};
            }
            const auto bytes = packet.data();
            lwkit::ModuleEvent event{};
            if (lwkit::decodeEvent(bytes.constData(), bytes.size(), event)) {
                readyReceived |= event.kind == lwkit::EventKind::ready && event.session == 18;
            } else {
                return bytes;
            }
        }
        return {};
    };

    QVERIFY(exchange("KMR1 1 TX_START").startsWith("KMR1 1 ERR\n"));
    QVERIFY(exchange("KMR1 2 ENABLE 47122 47121 18").startsWith("KMR1 2 ERR\n"));
    QUdpSocket playback, pcm;
    QVERIFY(bindLoopback(playback));
    QVERIFY(bindLoopback(pcm));
    const auto pcmPort = pcm.localPort();
    const auto args = QByteArray::number(pcmPort) + ' ' + QByteArray::number(playback.localPort()) + " 18";
    QVERIFY(exchange("KMR1 3 ENABLE " + args).startsWith("KMR1 3 ERR\n"));
    pcm.close();
    const auto retry = "KMR1 4 ENABLE " + args;
    QCOMPARE(exchange(retry), QByteArray("KMR1 4 OK"));
    QCOMPARE(exchange(retry), QByteArray("KMR1 4 OK"));
    QVERIFY(readyReceived);
    QCOMPARE(exchange("KMR1 5 DISABLE"), QByteArray("KMR1 5 OK"));
    QVERIFY(pcm.bind(QHostAddress::LocalHost, pcmPort, QUdpSocket::DontShareAddress));
}

void Integration::sstvUdpControl()
{
    using namespace kmsstv::wire;
    QUdpSocket client;
    QVERIFY(client.bind(QHostAddress::LocalHost, guiPort, QUdpSocket::DontShareAddress));
    kmsstv::SstvInterface worker;
    worker.startUdpControl();
    kmsstv::SstvInterface duplicate;
    QVERIFY_EXCEPTION_THROWN(duplicate.startUdpControl(), std::runtime_error);

    QUdpSocket stray, pcm, playback;
    QVERIFY(bindLoopback(stray));
    QVERIFY(bindLoopback(pcm));
    QVERIFY(bindLoopback(playback));
    const QByteArray wrongSource("KMS1 99 DISABLE");
    QCOMPARE(stray.writeDatagram(wrongSource, QHostAddress::LocalHost, controlPort),
             qint64(wrongSource.size()));
    QVERIFY(!client.waitForReadyRead(100));

    bool readyReceived = false;
    const auto exchange = [&](const QByteArray& request) -> QByteArray {
        if (client.writeDatagram(request, QHostAddress::LocalHost, controlPort) != request.size()) {
            return {};
        }
        while (client.hasPendingDatagrams() || client.waitForReadyRead(1000)) {
            const auto packet = client.receiveDatagram();
            if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != controlPort) {
                return {};
            }
            const auto bytes = packet.data();
            lwkit::ModuleEvent event{};
            if (lwkit::decodeEvent(bytes.constData(), bytes.size(), event)) {
                readyReceived |= event.kind == lwkit::EventKind::ready && event.session == 23;
            } else {
                return bytes;
            }
        }
        return {};
    };
    const auto pcmPort = pcm.localPort();
    const auto args = QByteArray::number(pcmPort) + ' ' + QByteArray::number(playback.localPort()) + " 23";
    QVERIFY(exchange("KMS1 1 ENABLE 47124 47121 23").startsWith("KMS1 1 ERR\n"));
    QVERIFY(exchange("KMS1 2 ENABLE " + args).startsWith("KMS1 2 ERR\n"));
    pcm.close();
    const auto enable = "KMS1 3 ENABLE " + args;
    QCOMPARE(exchange(enable), QByteArray("KMS1 3 OK"));
    QCOMPARE(exchange(enable), QByteArray("KMS1 3 OK"));
    QVERIFY(readyReceived);
    QVERIFY(exchange("KMS1 4 TX_START 296\nimage.png").startsWith("KMS1 4 ERR\n"));
    QVERIFY(exchange("KMS1 5 TX_START 40\n").startsWith("KMS1 5 ERR\n"));
    QCOMPARE(exchange("KMS1 6 DISABLE"), QByteArray("KMS1 6 OK"));
    QVERIFY(pcm.bind(QHostAddress::LocalHost, pcmPort, QUdpSocket::DontShareAddress));
}

void Integration::kgstvUdpControl()
{
    using namespace kmkgstv::wire;
    QUdpSocket client, pcm;
    QVERIFY(client.bind(QHostAddress::LocalHost, guiPort, QUdpSocket::DontShareAddress));
    QVERIFY(bindLoopback(pcm));
    kmkgstv::KgstvInterface worker;
    worker.startUdpControl();
    kmkgstv::KgstvInterface duplicate;
    QVERIFY_EXCEPTION_THROWN(duplicate.startUdpControl(), std::runtime_error);

    QUdpSocket stray;
    QVERIFY(bindLoopback(stray));
    const QByteArray wrongSource("KMG1 99 DISABLE");
    QCOMPARE(stray.writeDatagram(wrongSource, QHostAddress::LocalHost, controlPort),
             qint64(wrongSource.size()));
    QVERIFY(!client.waitForReadyRead(100));

    bool readyReceived = false;
    const auto exchange = [&](const QByteArray& request) -> QByteArray {
        if (client.writeDatagram(request, QHostAddress::LocalHost, controlPort) != request.size()) {
            return {};
        }
        while (client.hasPendingDatagrams() || client.waitForReadyRead(1000)) {
            const auto packet = client.receiveDatagram();
            if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != controlPort) {
                return {};
            }
            const auto bytes = packet.data();
            lwkit::ModuleEvent event{};
            if (lwkit::decodeEvent(bytes.constData(), bytes.size(), event)) {
                readyReceived |= event.kind == lwkit::EventKind::ready && event.session == 29;
            } else {
                return bytes;
            }
        }
        return {};
    };

    const auto pcmPort = pcm.localPort();
    const auto args = QByteArray::number(pcmPort) + " 29 2";
    QVERIFY(exchange("KMG1 1 ENABLE 47125 29 0").startsWith("KMG1 1 ERR\n"));
    QVERIFY(exchange("KMG1 2 ENABLE " + args).startsWith("KMG1 2 ERR\n"));
    pcm.close();
    const auto enable = "KMG1 3 ENABLE " + args;
    QCOMPARE(exchange(enable), QByteArray("KMG1 3 OK"));
    QCOMPARE(exchange(enable), QByteArray("KMG1 3 OK"));
    QVERIFY(readyReceived);
    QCOMPARE(exchange("KMG1 4 RX_MODE 0"), QByteArray("KMG1 4 OK"));
    QCOMPARE(exchange("KMG1 5 RX_MODE 2"), QByteArray("KMG1 5 OK"));
    QVERIFY(exchange("KMG1 6 RX_MODE 3").startsWith("KMG1 6 ERR\n"));
    QVERIFY(exchange("KMG1 7 TX_START").startsWith("KMG1 7 ERR\n"));
    QCOMPARE(exchange("KMG1 8 DISABLE"), QByteArray("KMG1 8 OK"));
    QCOMPARE(exchange("KMG1 9 ENABLE " + args + ' ' + QByteArray::number(stray.localPort())),
             QByteArray("KMG1 9 OK"));
    QVERIFY(exchange("KMG1 10 TX_START 0 DL0TEST\nimage.png").startsWith("KMG1 10 ERR\nTX_START mode"));
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto missing = files.filePath(QStringLiteral("missing.png")).toUtf8();
    QCOMPARE(exchange("KMG1 11 TX_START DL0TEST\n" + missing), QByteArray("KMG1 11 OK"));
    QCOMPARE(exchange("KMG1 12 DISABLE"), QByteArray("KMG1 12 OK"));
    QVERIFY(exchange("KMG1 13 RX_MODE 1").startsWith("KMG1 13 ERR\nEnable KG-STV"));
    QVERIFY(pcm.bind(QHostAddress::LocalHost, pcmPort, QUdpSocket::DontShareAddress));
}

void Integration::kgstvPicture()
{
    std::unique_ptr<ModePage> page(kgstvMode().makePage(nullptr));
    page->resize(800, 500);
    page->show();
    auto* picture = page->findChild<QWidget*>(QStringLiteral("kgstvPicture"));
    auto* status = page->findChild<QLabel*>(QStringLiteral("kgstvStatus"));
    auto* modulation = page->findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
    QVERIFY(picture && status && modulation);
    auto* txPicture = page->findChild<QFrame*>(QStringLiteral("kgstvTxPicture"));
    auto* txInfo = page->findChild<QLabel*>(QStringLiteral("kgstvTxInfo"));
    auto* txModulation = page->findChild<QComboBox*>(QStringLiteral("kgstvTxModulation"));
    auto* callsign = page->findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
    auto* send = page->findChild<QPushButton*>(QStringLiteral("kgstvSendButton"));
    QVERIFY(txPicture && txInfo && txModulation && callsign && send);
    QCOMPARE(txModulation->currentData().toInt(), int(kmkgstv::Mode::msk));
    QSignalSpy modeChanged(page.get(), &ModePage::receiveModeRequested);
    modulation->setCurrentIndex(2);
    QCOMPARE(modeChanged.size(), 1);
    QCOMPARE(modeChanged.first().at(0).toInt(), int(kmkgstv::Mode::fsk4));
    page->setRadioState(true, false);
    QVERIFY(modulation->isEnabled());
    QVERIFY(txModulation->isEnabled());

    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto imageFile = files.filePath(QStringLiteral("TX Vorschau Größe.png"));
    QImage source(300, 120, QImage::Format_RGB32);
    source.fill(QColor(48, 170, 85));
    QVERIFY(source.save(imageFile));
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(imageFile)});
    QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(txPicture, &enter);
    QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(txPicture, &drop);
    QVERIFY(enter.isAccepted() && drop.isAccepted());
    QTRY_COMPARE_WITH_TIMEOUT(txInfo->text(), QStringLiteral("TX Vorschau Größe.png"), 3000);
    const auto preview = txPicture->grab().toImage();
    QCOMPARE(preview.pixelColor(preview.rect().center()), QColor(48, 170, 85));
    QVERIFY(!send->isEnabled());
    page->setRadioState(true, false);
    QVERIFY(!send->isEnabled());
    callsign->setText(QStringLiteral("DL0>"));
    QVERIFY(!send->isEnabled());
    callsign->setText(QStringLiteral(" DL0TEST "));
    QVERIFY(send->isEnabled());
    QSignalSpy started(page.get(), &ModePage::startRequested);
    send->click();
    QCOMPARE(started.size(), 1);
    QCOMPARE(started.first().at(0).toString(), imageFile);
    QCOMPARE(started.first().at(1).toInt(), int(kmkgstv::Mode::msk));
    QCOMPARE(started.first().at(2).toString(), QStringLiteral("DL0TEST"));
    txModulation->setCurrentIndex(txModulation->findData(int(kmkgstv::Mode::fsk4)));
    QCOMPARE(modeChanged.size(), 1);
    send->click();
    QCOMPARE(started.size(), 2);
    QCOMPARE(started.last().at(1).toInt(), int(kmkgstv::Mode::fsk4));
    page->setRadioState(true, true);
    QVERIFY(!modulation->isEnabled());
    QVERIFY(!txModulation->isEnabled());
    QVERIFY(!callsign->isEnabled());
    QVERIFY(send->isEnabled());
    QSignalSpy stopped(page.get(), &ModePage::stopRequested);
    send->click();
    QCOMPARE(stopped.size(), 1);
    page->setRadioState(false, false);
    QVERIFY(modulation->isEnabled());
    QVERIFY(txModulation->isEnabled());

    QByteArray tile("KGST", 4);
    tile.append(QByteArray(kmkgstv::maxImageDatagramBytes - 4, '\0'));
    tile[4] = 1;
    tile[5] = static_cast<char>(kmkgstv::ImageMessageType::tile);
    tile[6] = static_cast<char>(kmkgstv::Mode::msk);
    tile[11] = 1;
    tile[12] = 10;
    tile[13] = 7;
    tile[15] = 1;
    for (std::size_t byte = kmkgstv::imageHeaderBytes; byte < kmkgstv::maxImageDatagramBytes; byte += 3) {
        tile[static_cast<int>(byte)] = char(190);
    }
    page->receive(tile);
    page->receive(tile);
    QVERIFY(status->text().contains(QStringLiteral("1 / 300")));
    const auto rendered = picture->grab().toImage();
    QRect imageRect(QPoint{}, QSize(kmkgstv::imageWidth, kmkgstv::imageHeight)
                                .scaled(rendered.size(), Qt::KeepAspectRatio));
    imageRect.moveCenter(rendered.rect().center());
    QCOMPARE(rendered.pixelColor(imageRect.left() + imageRect.width() * 168 / 320,
                                 imageRect.top() + imageRect.height() / 2), QColor(190, 0, 0));

    auto end = tile.left(kmkgstv::imageHeaderBytes);
    end[5] = static_cast<char>(kmkgstv::ImageMessageType::end);
    end[12] = end[13] = '\0';
    page->receive(end);
    QVERIFY(status->text().contains(QStringLiteral("Unvollständig")));
}


void Integration::hsmodemPicture()
{
    using lwkit::EventKind;
    using HsMode = kmhsmodem::Mode;
    std::unique_ptr<ModePage> page(kgstvMode().makePage(nullptr));
    page->resize(800, 500);
    page->show();

    auto* rx = page->findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
    auto* tx = page->findChild<QComboBox*>(QStringLiteral("kgstvTxModulation"));
    auto* callsign = page->findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
    auto* send = page->findChild<QPushButton*>(QStringLiteral("kgstvSendButton"));
    auto* status = page->findChild<QLabel*>(QStringLiteral("kgstvStatus"));
    auto* picture = page->findChild<QWidget*>(QStringLiteral("kgstvPicture"));
    auto* plot = page->spectrumSidePanel();
    QVERIFY(rx && tx && callsign && send && status && picture && plot);

    QTemporaryDir files;
    QVERIFY(files.isValid());
    QSettings preferences(files.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    page->bindSettings(preferences);
    rx->setCurrentIndex(rx->findData(int(kmkgstv::Mode::msk)));
    tx->setCurrentIndex(tx->findData(int(kmkgstv::Mode::fsk4)));
    QSignalSpy selected(page.get(), &ModePage::receiveModeRequested);

    const auto path = files.filePath(QStringLiteral("Bild Test.png"));
    QImage image(96, 72, QImage::Format_RGB32);
    image.fill(QColor(190, 48, 78));
    std::uint32_t noise = 7;
    for (int y = 0; y < 28; ++y) {
        for (int x = 0; x < 32; ++x) {
            noise = 1664525 * noise + 1013904223;
            image.setPixel(x, y, qRgb(noise >> 24, (noise >> 16) & 255, (noise >> 8) & 255));
        }
    }
    QVERIFY(image.save(path));
    page->transmitImage()->load(path);
    QTRY_VERIFY(page->transmitImage()->ready());
    page->setRadioState(true, false);
    QVERIFY(!send->isEnabled());

    tx->setCurrentIndex(tx->findData(int(HsMode::apsk8)));
    QCOMPARE(rx->currentText(), QStringLiteral("8APSK.6000bps"));
    QCOMPARE(selected.size(), 1);
    QVERIFY(!send->isEnabled() && !callsign->isEnabled());
    QCOMPARE(preferences.value(QStringLiteral("kgstv/rxModulation")).toInt(), int(HsMode::apsk8));

    QUdpSocket playback;
    QVERIFY(bindLoopback(playback));
    const auto inputPort = reserveModemAudioPort();
    QVERIFY(inputPort > 0);
    connect(&playback, &QUdpSocket::readyRead, &playback, [&] {
        while (playback.hasPendingDatagrams()) {
            const auto datagram = playback.receiveDatagram().data();
            lwkit::ModuleEvent event{};
            if (!lwkit::decodeEvent(datagram.constData(), datagram.size(), event)) {
                playback.writeDatagram(datagram, QHostAddress::LocalHost, inputPort);
            } else if (event.kind == EventKind::txFinished) {
                for (int n = 0; n < 10; ++n) {
                    playback.writeDatagram(QByteArray(240, '\0'), QHostAddress::LocalHost, inputPort);
                }
            }
        }
    });

    QUdpSocket legacyGuiPort;
    QVERIFY(legacyGuiPort.bind(QHostAddress::LocalHost, kmhsmodem::wire::guiPort,
                               QUdpSocket::DontShareAddress));
    QUdpSocket legacyControlPort;
    QVERIFY(legacyControlPort.bind(QHostAddress::LocalHost, kmhsmodem::wire::controlPort,
                                   QUdpSocket::DontShareAddress));
    auto modem = makeHsmodemInterface();
    bool finished = false;
    connect(modem.get(), &Modem::eventReceived, this, [&](const QByteArray& packet) {
        lwkit::ModuleEvent event{};
        if (lwkit::decodeEvent(packet.constData(), packet.size(), event)) {
            if (event.kind == EventKind::txFinished) {
                finished = true;
            }
        }
    });
    bool earlyBlock = false;
    bool lockedWithPoints = false;
    QByteArray lastLockedDatagram;
    connect(modem.get(), &Modem::payloadReceived, page.get(), [&](const QByteArray& packet) {
        kmhsmodem::ImageMessage message;
        if (kmhsmodem::decodeImagePacket(packet.constData(), std::size_t(packet.size()), message) &&
            message.type == kmhsmodem::ImageMessageType::block && !finished) {
            earlyBlock = true;
        }
        page->receive(packet);
        kmhsmodem::ConstellationPacket iq{};
        if (kmhsmodem::decodeConstellationPacket(packet.constData(), packet.size(), iq) &&
            iq.locked && int(iq.mode) == rx->currentData().toInt() && iq.session == 60 &&
            std::any_of(iq.points.begin(), iq.points.end(), [](char byte) { return byte != 0; })) {
            lockedWithPoints |= plot->accessibleDescription() == QStringLiteral("Synchronisiert");
            lastLockedDatagram = packet;
        }
    });
    modem->enable({inputPort, playback.localPort(), 60, int(HsMode::apsk8)});
    page->setRadioState(true, false);
    QVERIFY(send->isEnabled());
    auto legacy = makeKgstvInterface();
    QVERIFY_EXCEPTION_THROWN(legacy->enable({inputPort, playback.localPort(), 61}), std::runtime_error);
    QSignalSpy requested(page.get(), &ModePage::startRequested);

    for (const auto mode : {HsMode::apsk8, HsMode::qpsk4410}) {
        rx->setCurrentIndex(rx->findData(int(mode)));
        QCOMPARE(tx->currentData().toInt(), int(mode));
        QCOMPARE(plot->accessibleName(), mode == HsMode::apsk8 ? QStringLiteral("8APSK-Konstellation")
                                                              : QStringLiteral("QPSK-Konstellation"));
        QCOMPARE(plot->accessibleDescription(), QStringLiteral("Warte auf Empfang"));
        if (!lastLockedDatagram.isEmpty()) {
            page->receive(lastLockedDatagram); // A late 8APSK packet must not populate the QPSK plot.
            QCOMPARE(plot->accessibleDescription(), QStringLiteral("Warte auf Empfang"));
        }
        modem->setReceiveMode(int(mode));
        finished = false;
        earlyBlock = false;
        lockedWithPoints = false;
        send->click();
        QVERIFY(!requested.isEmpty());
        const auto request = requested.takeFirst();
        QCOMPARE(request[0].toString(), path);
        QCOMPARE(request[1].toInt(), int(mode));
        QVERIFY(request[2].toString().isEmpty());
        modem->startTransmit(request[0].toString(), request[1].toInt());
        QTRY_VERIFY_WITH_TIMEOUT(finished && status->text().contains(QStringLiteral("Vollständig")), 22000);
        QVERIFY(earlyBlock);
        QVERIFY(lockedWithPoints);
        QTRY_COMPARE(plot->accessibleDescription(), QStringLiteral("Warte auf Empfang"));
        QVERIFY(status->text().contains(QStringLiteral("Blöcke")));
        QVERIFY(status->text().contains(QStringLiteral("Bild_Test.jpg")));
        const auto displayed = picture->grab().toImage();
        const auto color = displayed.pixelColor(displayed.rect().center());
        QVERIFY(color.red() > 175 && color.green() < 65 && color.blue() < 95);
    }

    rx->setCurrentIndex(rx->findData(int(kmkgstv::Mode::msk)));
    QCOMPARE(tx->currentData().toInt(), int(kmkgstv::Mode::fsk4));
    QVERIFY(callsign->isEnabled() && !send->isEnabled());
    modem->disable();
    legacy->enable({inputPort, playback.localPort(), 61});
    legacy->disable();
}


void Integration::hsmodemRestartPreview()
{
    using kmhsmodem::ImageMessageType;
    namespace hsWire = kmhsmodem::wire;
    const QSize dimensions(320, 259);
    QImage source(dimensions, QImage::Format_RGB32);
    {
        QPainter painter(&source);
        painter.fillRect(0, 0, dimensions.width(), 64, QColor(210, 30, 40));
        painter.fillRect(0, 64, dimensions.width(), 128, QColor(50, 190, 50));
        painter.fillRect(0, 192, dimensions.width(), dimensions.height() - 192, QColor(30, 40, 210));
    }
    const auto jpeg = encodeRestartJpeg(source, 85);
    const auto index = readRestartJpeg({jpeg.constData(), std::size_t(jpeg.size())}, jpeg.size());
    QVERIFY(index);
    QCOMPARE(QImage::fromData(jpeg, "jpeg").size(), dimensions);
    QCOMPARE(index->decodeStrip(jpeg, index->stripCount() - 1).height(), 3);
    const auto missingStrip = index->stripCount() / 2;
    const auto missingBlock = hsWire::imageBlockIndex(index->offsets[missingStrip]);
    QVERIFY(hsWire::imageBlockOffset(missingBlock) >= std::size_t(index->header.size()));
    QVERIFY(hsWire::imageBlockOffset(missingBlock + 1) < std::size_t(index->offsets[index->stripCount() - 1]));

    std::unique_ptr<ModePage> page(kgstvMode().makePage(nullptr));
    page->resize(800, 500);
    page->show();
    auto* rx = page->findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
    auto* display = page->findChild<QWidget*>(QStringLiteral("kgstvPicture"));
    auto* status = page->findChild<QLabel*>(QStringLiteral("kgstvStatus"));
    QVERIFY(rx && display && status);
    QSignalSpy received(page.get(), &ModePage::imageReceived);
    for (const auto mode : {kmhsmodem::Mode::apsk8, kmhsmodem::Mode::qpsk4410}) {
        rx->setCurrentIndex(rx->findData(int(mode)));
        const auto send = [&](ImageMessageType type, int offset, const QByteArray& payload) {
            QByteArray packet(int(kmhsmodem::imageHeaderBytes), '\0');
            std::memcpy(packet.data(), "HSM1", 4);
            packet[4] = char(type);
            packet[5] = char(mode);
            packet[6] = char(kmhsmodem::image_wire::blockStream);
            auto* bytes = reinterpret_cast<std::uint8_t*>(packet.data());
            lwkit::putEventWord(bytes + 8, 1);
            lwkit::putEventWord(bytes + 12, 1);
            lwkit::putEventWord(bytes + 16, std::uint32_t(jpeg.size()));
            lwkit::putEventWord(bytes + 20, std::uint32_t(offset));
            packet += payload;
            page->receive(packet);
        };
        send(ImageMessageType::begin, 0, QByteArrayLiteral("Test.jpg"));
        for (std::size_t block = 0; block < hsWire::imageBlockCount(jpeg.size()); ++block) {
            if (block != missingBlock) {
                const auto offset = int(hsWire::imageBlockOffset(block));
                send(ImageMessageType::block, offset, jpeg.mid(offset, int(hsWire::imageBlockCapacity(block))));
            }
        }

        const auto rendered = display->grab().toImage();
        QRect imageRect(QPoint{}, dimensions.scaled(rendered.size(), Qt::KeepAspectRatio));
        imageRect.moveCenter(rendered.rect().center());
        const auto pixel = [&](int row) {
            return rendered.pixelColor(imageRect.center().x(),
                                       imageRect.top() + imageRect.height() * row / dimensions.height());
        };
        QVERIFY(pixel(24).red() > 180);
        QCOMPARE(pixel(missingStrip * index->stripHeight + 5), QColor(Qt::black));
        QVERIFY(pixel(243).blue() > 180);
        send(ImageMessageType::end, jpeg.size(), {});
        QVERIFY(status->text().contains(QStringLiteral("Unvollständig")));
        QVERIFY(received.isEmpty());
        const auto offset = int(hsWire::imageBlockOffset(missingBlock));
        send(ImageMessageType::block, offset, jpeg.mid(offset, int(hsWire::imageBlockCapacity(missingBlock))));
        QVERIFY(status->text().contains(QStringLiteral("Vollständig")));
        QCOMPARE(received.size(), 1);
        QCOMPARE(received.takeFirst().first().value<QImage>().size(), dimensions);
        const auto complete = display->grab().toImage();
        QVERIFY(complete.pixelColor(imageRect.center()).green() > 170);
    }
}

void Integration::modemHandover()
{
    using KgstvMode = kmkgstv::Mode;
    using lwkit::EventKind;
    QUdpSocket playback;
    QVERIFY(bindLoopback(playback));
    const auto inputPort = reserveModemAudioPort();
    QVERIFY(inputPort > 0);

    std::vector<std::pair<EventKind, std::uint32_t>> events;
    const auto rememberEvent = [&](const QByteArray& packet) {
        lwkit::ModuleEvent event{};
        if (lwkit::decodeEvent(packet.constData(), packet.size(), event)) {
            events.emplace_back(event.kind, event.session);
        }
    };
    const auto received = [&](EventKind kind, std::uint32_t session) {
        return std::find(events.cbegin(), events.cend(), std::pair{kind, session}) != events.cend();
    };
    std::vector<std::pair<EventKind, std::uint32_t>> markers;
    int outputPackets = 0;
    connect(&playback, &QUdpSocket::readyRead, &playback, [&] {
        while (playback.hasPendingDatagrams()) {
            const auto datagram = playback.receiveDatagram().data();
            lwkit::ModuleEvent event{};
            if (lwkit::decodeEvent(datagram.constData(), datagram.size(), event)) {
                markers.emplace_back(event.kind, event.session);
            } else {
                ++outputPackets;
                playback.writeDatagram(datagram, QHostAddress::LocalHost, inputPort);
            }
        }
    });
    QByteArray decoded;
    bool imageStarted = false;
    bool receivedRow = false;
    bool imageEnded = false;
    auto receivedKgstvMode = KgstvMode::automatic;
    std::uint32_t receivedKgstvImage = 0;
    bool kgstvImageInterrupted = false;
    auto rtty = rttyMode().makeModem();
    auto sstv = sstvMode().makeModem();
    auto kgstv = kgstvMode().makeModem();
    connect(kgstv.get(), &Modem::eventReceived, this, rememberEvent);
    connect(rtty.get(), &Modem::eventReceived, this, rememberEvent);
    connect(sstv.get(), &Modem::eventReceived, this, rememberEvent);
    connect(rtty.get(), &Modem::payloadReceived, this, [&](const QByteArray& text) { decoded += text; });
    connect(sstv.get(), &Modem::payloadReceived, this, [&](const QByteArray& data) {
        kmsstv::ImageMessage image;
        if (!kmsstv::decodeImagePacket(data.constData(), std::size_t(data.size()), image)) {
            return;
        }
        if (image.type == kmsstv::ImageMessageType::begin && image.mode == kmsstv::Mode::martin2) {
            imageStarted = true;
        } else if (image.type == kmsstv::ImageMessageType::end && image.mode == kmsstv::Mode::martin2) {
            imageEnded = true;
        } else if (image.type == kmsstv::ImageMessageType::line && image.row == 0 &&
                   image.rgb[3 * 160] > 160 && image.rgb[3 * 160 + 1] < 100) {
            receivedRow = true;
        }
    });
    connect(kgstv.get(), &Modem::payloadReceived, this, [&](const QByteArray& data) {
        kmkgstv::ImageMessage tile;
        if (!kmkgstv::decodeImagePacket(data.constData(), std::size_t(data.size()), tile)) {
            return;
        }
        if (tile.type == kmkgstv::ImageMessageType::end && tile.mode == KgstvMode::msk) {
            kgstvImageInterrupted = tile.interrupted;
        }
        if (tile.type == kmkgstv::ImageMessageType::tile &&
            !tile.convolution && tile.rgb[0] > 150 && tile.rgb[1] < 100) {
            receivedKgstvMode = tile.mode;
            receivedKgstvImage = tile.imageId;
        }
    });
    const ModemPorts rttyPorts{inputPort, playback.localPort(), 1};
    const ModemPorts sstvPorts{inputPort, playback.localPort(), 2};
    const ModemPorts kgstvPorts{inputPort, playback.localPort(), 3, int(KgstvMode::automatic)};
    rtty->enable(rttyPorts);
    QTRY_VERIFY(received(EventKind::ready, 1));

    // An enabled RTTY keeps the RX port even when its TX worker is idle.
    QVERIFY_EXCEPTION_THROWN(sstv->enable(sstvPorts), std::runtime_error);
    QTest::qWait(30);
    QCOMPARE(outputPackets, 0);
    rtty->startTransmit({}, 0);
    rtty->sendText(QByteArrayLiteral("AK7\n"));
    QTRY_VERIFY_WITH_TIMEOUT(decoded.contains("AK7\r\n"), 4000);

    rtty->stopTransmit();
    QTRY_VERIFY(received(EventKind::txAborted, 1));
    const auto rttyStarted = std::pair{EventKind::txStarted, std::uint32_t(1)};
    const auto rttyAborted = std::pair{EventKind::txAborted, std::uint32_t(1)};
    QTRY_VERIFY(std::find(markers.cbegin(), markers.cend(), rttyAborted) != markers.cend());
    QVERIFY(markers.front() == rttyStarted);
    QVERIFY_EXCEPTION_THROWN(sstv->enable(sstvPorts), std::runtime_error);
    rtty->disable();

    sstv->enable(sstvPorts);
    QTRY_VERIFY(received(EventKind::ready, 2));
    QTemporaryDir images;
    QVERIFY(images.isValid());
    const auto file = images.filePath(QStringLiteral("Testbild Größe.png"));
    QImage image(320, 256, QImage::Format_RGB32);
    image.fill(QColor(190, 48, 78));
    QVERIFY(image.save(file));

    sstv->startTransmit(images.filePath(QStringLiteral("missing.png")), int(kmsstv::Mode::martin2));
    QTRY_VERIFY(received(EventKind::txFailed, 2));
    sstv->startTransmit(file, int(kmsstv::Mode::martin2));
    QTRY_VERIFY_WITH_TIMEOUT(imageStarted && receivedRow, 4000);
    sstv->stopTransmit();
    QTRY_VERIFY(received(EventKind::txAborted, 2));
    const auto sstvAborted = std::pair{EventKind::txAborted, std::uint32_t(2)};
    QTRY_VERIFY(std::find(markers.cbegin(), markers.cend(), sstvAborted) != markers.cend());

    QVERIFY_EXCEPTION_THROWN(kgstv->enable(kgstvPorts), std::runtime_error);
    sstv->disable();
    QTRY_VERIFY(imageEnded);
    kgstv->enable(kgstvPorts);
    QTRY_VERIFY(received(EventKind::ready, 3));
    QVERIFY_EXCEPTION_THROWN(rtty->enable({inputPort, playback.localPort(), 5}), std::runtime_error);
    const auto callsign = QStringLiteral("DL0TEST");
    QVERIFY_EXCEPTION_THROWN(kgstv->startTransmit(file, int(KgstvMode::msk), QStringLiteral("DL0>")),
                             std::invalid_argument);
    kgstv->startTransmit(images.filePath(QStringLiteral("missing.png")), int(KgstvMode::msk), callsign);
    QTRY_VERIFY(received(EventKind::txFailed, 3));

    for (const auto mode : {KgstvMode::msk, KgstvMode::fsk4}) {
        const auto session = kgstvPorts.session;
        events.clear();
        markers.clear();
        kgstv->setReceiveMode(int(mode));
        if (mode == KgstvMode::fsk4) {
            QTRY_VERIFY(kgstvImageInterrupted);
        }
        const auto previousImage = receivedKgstvImage;
        kgstv->startTransmit(file, int(mode), callsign);
        QTRY_VERIFY_WITH_TIMEOUT(receivedKgstvMode == mode, 4500);
        QVERIFY(receivedKgstvImage > previousImage);
        QVERIFY(received(EventKind::txStarted, session));
        const auto started = std::pair{EventKind::txStarted, session};
        QVERIFY(std::find(markers.cbegin(), markers.cend(), started) != markers.cend());
        kgstv->stopTransmit();
        QTRY_VERIFY(received(EventKind::txAborted, session));
        const auto aborted = std::pair{EventKind::txAborted, session};
        QTRY_VERIFY(std::find(markers.cbegin(), markers.cend(), aborted) != markers.cend());
    }
    kgstv->disable();
    rtty->enable({inputPort, playback.localPort(), 5});
    QTRY_VERIFY(received(EventKind::ready, 5));
    rtty->disable();
}

void Integration::waterfallText()
{
    using lwkit::EventKind;
    const auto& mode = *findMode(QStringLiteral("wftext"));
    std::unique_ptr<ModePage> page(mode.makePage(nullptr));
    auto modem = mode.makeModem();
    auto* text = page->findChild<QLineEdit*>(QStringLiteral("waterfallText"));
    auto* row = page->findChild<QComboBox*>(QStringLiteral("waterfallTextRowMs"));
    auto* level = page->findChild<QSpinBox*>(QStringLiteral("waterfallTextLevel"));
    auto* send = page->findChild<QPushButton*>(QStringLiteral("waterfallTextSend"));
    QVERIFY(text && row && level && send);
    QCOMPARE(row->currentData().toInt(), 100);
    QCOMPARE(level->value(), 100);
    QVERIFY(!send->isEnabled());

    QUdpSocket playback;
    QVERIFY(bindLoopback(playback));
    constexpr std::uint32_t session = 42;
    EventKind lastEvent{};
    connect(modem.get(), &Modem::eventReceived, this, [&](const QByteArray& data) {
        lwkit::ModuleEvent event{};
        QVERIFY(lwkit::decodeEvent(data.constData(), data.size(), event));
        QCOMPARE(event.session, session);
        lastEvent = event.kind;
    });
    modem->enable({0, playback.localPort(), session});
    QTRY_VERIFY(lastEvent == EventKind::ready);
    page->setRadioState(true, false);
    text->setText(QStringLiteral("  "));
    QVERIFY(!send->isEnabled());
    text->clear();
    QTest::keyClicks(text, "a@");
    QCOMPARE(text->text(), QStringLiteral("a"));
    row->setCurrentIndex(row->findData(120));
    level->setValue(75);

    bool sawPcm = false;
    QByteArray pcm;
    quint16 sender = 0;
    EventKind lastMarker{};
    connect(&playback, &QUdpSocket::readyRead, this, [&] {
        while (playback.hasPendingDatagrams()) {
            const auto packet = playback.receiveDatagram();
            const auto data = packet.data();
            lwkit::ModuleEvent event{};
            if (lwkit::decodeEvent(data.constData(), data.size(), event)) {
                QCOMPARE(event.session, session);
                lastMarker = event.kind;
                if (lastMarker == EventKind::txStarted) {
                    sender = packet.senderPort();
                }
            } else {
                QCOMPARE(data.size(), 240);
                sawPcm = true;
                pcm.append(data);
            }
            QCOMPARE(packet.senderPort(), sender);
        }
    });
    connect(page.get(), &ModePage::waterfallTextRequested, this,
            [&](const QString& message, int rowMs, int percent) {
        modem->startWaterfallText(message, rowMs, percent);
    });
    connect(page.get(), &ModePage::stopRequested, this, [&] { modem->stopTransmit(); });

    send->click();
    QTRY_VERIFY(lastEvent == EventKind::txStarted);
    page->setRadioState(true, true);
    QVERIFY(text->isReadOnly());
    QVERIFY(!row->isEnabled() && !level->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(lastMarker == EventKind::txFinished &&
                             lastEvent == EventKind::txFinished, 4000);
    // Thirteen rows for one character including the lead-in, plus 300 ms of silence.
    QCOMPARE(pcm.size(), (13 * 120 + 300) / 10 * 240);
    int peak = 0;
    for (int i = 0; i < pcm.size(); i += 2) {
        const int bits = std::uint8_t(pcm.at(i)) | (std::uint8_t(pcm.at(i + 1)) << 8);
        peak = std::max(peak, std::abs(bits < 32768 ? bits : bits - 65536));
    }
    QVERIFY(peak > 23000 && peak <= 24575);

    page->setRadioState(true, false);
    sawPcm = false;
    send->click();
    QTRY_VERIFY(lastEvent == EventKind::txStarted && sawPcm);
    page->setRadioState(true, true);
    send->click();
    QTRY_VERIFY(lastMarker == EventKind::txAborted && lastEvent == EventKind::txAborted);
    modem->disable();
}

void Integration::workspace()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-Test"));
    disableAudioForLayoutTest();
    applyDarkTheme();

    MainWindow window;
    window.show();
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* pages = window.findChild<QStackedWidget*>();
    QVERIFY(selector && pages);
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("audioToggle")));
    auto* gain = window.findChild<QSlider*>(QStringLiteral("rxLevel"));
    QVERIFY(gain);
    QVERIFY(!gain->isEnabled());
    QCOMPARE(selector->count(), 7);
    auto* waterfallId = window.findChild<QCheckBox*>(QStringLiteral("waterfallId"));
    QVERIFY(waterfallId && waterfallId->isEnabled() && !waterfallId->isChecked());
    QCOMPARE(rttyMode().waterfallIdLabel(0), QStringLiteral("RTTY"));
    QCOMPARE(sstvMode().waterfallIdLabel(int(kmsstv::Mode::martin2)), QStringLiteral("SSTV MARTIN2"));
    QCOMPARE(sstvMode().waterfallIdLabel(int(kmsstv::Mode::scottie1)), QStringLiteral("SSTV SCOTTIE1"));
    QCOMPARE(sstvMode().waterfallIdLabel(int(kmsstv::Mode::scottie2)), QStringLiteral("SSTV SCOTTIE2"));
    QCOMPARE(kgstvMode().waterfallIdLabel(int(kmkgstv::Mode::fsk4)), QStringLiteral("KG-STV 4L-FSK"));
    QCOMPARE(kgstvMode().waterfallIdLabel(int(kmhsmodem::Mode::apsk8)), QStringLiteral("KG-STV 8APSK"));
    QCOMPARE(kgstvMode().waterfallIdLabel(int(kmhsmodem::Mode::qpsk4410)), QStringLiteral("KG-STV QPSK"));
    auto* averaging = window.findChild<QAction*>(QStringLiteral("spectrumAveraging"));
    QVERIFY(averaging && averaging->isCheckable() && averaging->isChecked());
    QTRY_VERIFY(pages->currentWidget()->findChild<QPlainTextEdit*>()->isVisible());
    selector->setCurrentIndex(selector->findData(QStringLiteral("sstv")));
    auto* sstvSend = window.findChild<QPushButton*>(QStringLiteral("sendButton"));
    QVERIFY(sstvSend);
    QTRY_VERIFY(sstvSend->isVisible());
    QVERIFY(!sstvSend->isEnabled());
    const auto screenshots = qEnvironmentVariable("KMDIGI_TEST_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/sstv.png")));
    }
    selector->setCurrentIndex(selector->findData(QStringLiteral("kgstv")));
    auto* modulation = window.findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
    auto* level = window.findChild<QSlider*>(QStringLiteral("txLevel"));
    auto* kgstvPlot = window.findChild<QWidget*>(QStringLiteral("kgstvConstellation"));
    QVERIFY(modulation && level && kgstvPlot);
    QTRY_VERIFY(modulation->isVisible());
    QCOMPARE(modulation->count(), 5);
    QVERIFY(level->isVisible());
    auto* kgstvSend = window.findChild<QPushButton*>(QStringLiteral("kgstvSendButton"));
    QVERIFY(kgstvSend && kgstvSend->isVisible() && !kgstvSend->isEnabled());
    QVERIFY(!sstvSend->isVisible());
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/kgstv.png")));
    }
    QVERIFY(!kgstvPlot->isVisible());
    modulation->setCurrentIndex(modulation->findData(int(kmhsmodem::Mode::apsk8)));
    QTRY_VERIFY(kgstvPlot->isVisible());
    QCOMPARE(kgstvPlot->accessibleName(), QStringLiteral("8APSK-Konstellation"));
    modulation->setCurrentIndex(modulation->findData(int(kmhsmodem::Mode::qpsk4410)));
    QVERIFY(kgstvPlot->isVisible());
    QCOMPARE(kgstvPlot->accessibleName(), QStringLiteral("QPSK-Konstellation"));
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/kgstv-qpsk.png")));
    }
    modulation->setCurrentIndex(modulation->findData(int(kmkgstv::Mode::fsk4)));
    QTRY_VERIFY(!kgstvPlot->isVisible());
    selector->setCurrentIndex(selector->findData(QStringLiteral("wftext")));
    auto* text = window.findChild<QLineEdit*>(QStringLiteral("waterfallText"));
    auto* textSend = window.findChild<QPushButton*>(QStringLiteral("waterfallTextSend"));
    QVERIFY(text && textSend);
    QTRY_VERIFY(text->isVisible());
    QVERIFY(textSend->isVisible() && !textSend->isEnabled());
    QVERIFY(!waterfallId->isEnabled());
    QVERIFY(!averaging->isChecked());
    averaging->trigger();
    QVERIFY(averaging->isChecked());
    averaging->trigger();
    QVERIFY(!averaging->isChecked());
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/wftext.png")));
    }
    const auto bake = selector->findData(QStringLiteral("pskbake"));
    QVERIFY(bake >= 0);
    QCOMPARE(selector->itemText(bake), QStringLiteral("QO100-PSK-Bake"));
    selector->setCurrentIndex(bake);
    auto* beacon = window.findChild<QPlainTextEdit*>(QStringLiteral("pskBakeText"));
    QVERIFY(beacon && beacon->isReadOnly());
    QTRY_VERIFY(beacon->isVisible());
    QVERIFY(!waterfallId->isEnabled());
    QVERIFY(!level->isVisible());
    QVERIFY(!textSend->isVisible());

    const auto mmBake = selector->findData(QStringLiteral("mmbake"));
    QVERIFY(mmBake >= 0);
    QCOMPARE(selector->itemText(mmBake), QStringLiteral("QO100 MM-Bake"));
    auto* constellation = window.findChild<QWidget*>(QStringLiteral("mmBakeConstellation"));
    QVERIFY(constellation && !constellation->isVisible());
    selector->setCurrentIndex(mmBake);
    QTRY_VERIFY(constellation->isVisible());
    for (const auto* name : {"mmBakeCw", "mmBakeDx", "mmBakeBulletin"}) {
        auto* pane = pages->currentWidget()->findChild<QPlainTextEdit*>(QString::fromLatin1(name));
        QVERIFY(pane && pane->isVisible() && pane->isReadOnly());
    }
    QVERIFY(!level->isVisible());
    QVERIFY(!waterfallId->isEnabled());
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/mmbake.png")));
    }

    selector->setCurrentIndex(selector->findData(QStringLiteral("rtty")));
    QTRY_VERIFY(!constellation->isVisible());
    QTRY_VERIFY(!beacon->isVisible());
    QTRY_VERIFY(pages->currentWidget()->findChild<QPlainTextEdit*>()->isVisible());
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/rtty.png")));
    }
}


void Integration::aboutDialog()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    disableAudioForLayoutTest();
    QSettings().setValue(settings::language, QStringLiteral("en"));

    MainWindow window;
    auto* help = window.findChild<QMenu*>(QStringLiteral("helpMenu"));
    auto* action = window.findChild<QAction*>(QStringLiteral("aboutKMdigi"));
    QVERIFY(help && action && help->actions().contains(action));
    QCOMPARE(help->title(), QStringLiteral("&Help"));
    action->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("aboutKMdigiDialog"));
    QVERIFY(dialog && dialog->isVisible());
    QCOMPARE(dialog->windowTitle(), QStringLiteral("About KMdigi"));
    auto* details = dialog->findChild<QTextBrowser*>();
    QVERIFY(details);
    const auto text = details->toPlainText();
    QVERIFY(QRegularExpression(QStringLiteral(R"(^KMdigi \d+\.\d+\.\d+\b)")).match(text).hasMatch());
    QVERIFY(text.contains(QStringLiteral("Kurt Moraw (DJ0ABR)")));
    QVERIFY(text.contains(QStringLiteral("Licenses")));
    QVERIFY(text.contains(QStringLiteral("GPL-3.0-only")));
    dialog->close();
}

void Integration::ftWorkspace()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    disableAudioForLayoutTest();
    applyDarkTheme();

    MainWindow window;
    window.show();
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* page = window.findChild<FtPage*>();
    QVERIFY(selector && page);
    auto* submode = page->findChild<QComboBox*>(QStringLiteral("ftSubmode"));
    auto* table = page->findChild<QTableWidget*>(QStringLiteral("ftDecodes"));
    auto* onlyCq = page->findChild<QCheckBox*>(QStringLiteral("ftOnlyCq"));
    auto* cqButton = page->findChild<QPushButton*>(QStringLiteral("ftCallCq"));
    auto* abort = page->findChild<QPushButton*>(QStringLiteral("ftAbort"));
    auto* waterfallId = window.findChild<QCheckBox*>(QStringLiteral("waterfallId"));
    auto* waterfall = window.findChild<QWidget*>(QStringLiteral("audioWaterfall"));
    QVERIFY(submode && table && onlyCq && cqButton && abort && waterfallId && waterfall);
    QVERIFY(!page->findChild<QCheckBox*>(QStringLiteral("ftArmTx")));
    const int ftIndex = selector->findData(QStringLiteral("ft4-8"));
    QVERIFY(ftIndex >= 0);
    QCOMPARE(selector->itemText(ftIndex), QStringLiteral("FT4/8"));
    selector->setCurrentIndex(ftIndex);
    QTRY_VERIFY(page->isVisible());
    QCOMPARE(waterfall->parentWidget()->parentWidget(), page->waterfallHost());
    QCOMPARE(submode->currentText(), QStringLiteral("FT8"));
    QVERIFY(!cqButton->isEnabled());
    QVERIFY(!waterfallId->isEnabled() && !waterfallId->isVisible());

    ft8::Event cq(ft8::Event::Type::Rx);
    cq.rx = ft8::Decode{};
    cq.rx->message = ft8::parse_message("CQ K1ABC FN42");
    ft8::Event directed = cq;
    directed.rx->message = ft8::parse_message("W9XYZ K1ABC -09");
    ft8::Event freeText = cq;
    freeText.rx->message = ft8::parse_message("TNX 73");
    page->updateFt({{cq, directed, freeText}, {}});
    QCOMPARE(table->rowCount(), 3);
    QCOMPARE(table->item(0, 4)->text(), QStringLiteral("CQ K1ABC FN42"));
    auto* callsign = page->findChild<QLineEdit*>(QStringLiteral("ftCallsign"));
    auto* locator = page->findChild<QLineEdit*>(QStringLiteral("ftLocator"));
    QVERIFY(callsign && locator);
    callsign->setText(QStringLiteral("N0CALL"));
    locator->setText(QStringLiteral("EM18"));
    page->setRadioState(true, false);
    QVERIFY(cqButton->isEnabled());
    const auto hover = [table](int row) {
        auto* viewport = table->viewport();
        const auto pos = table->visualItemRect(table->item(row, 4)).center();
        QMouseEvent move(QEvent::MouseMove, pos, viewport->mapTo(viewport->window(), pos),
                         viewport->mapToGlobal(pos), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(viewport, &move);
    };
    hover(0);
    QTRY_COMPARE(table->viewport()->cursor().shape(), Qt::PointingHandCursor);
    hover(2);
    QTRY_COMPARE(table->viewport()->cursor().shape(), Qt::ArrowCursor);
    hover(1);
    QTRY_COMPARE(table->viewport()->cursor().shape(), Qt::PointingHandCursor);
    auto* slot = page->findChild<QProgressBar*>();
    QVERIFY(slot);
    int calls = 0;
    const auto callConnection = connect(page, &FtPage::commandRequested, &window,
                                        [&](const ft8::Command& request) {
        if (request.type == ft8::Command::Type::StartQso) ++calls;
    });
    const auto click = [table](int row) {
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                          table->visualItemRect(table->item(row, 4)).center());
    };
    click(2);
    QCOMPARE(calls, 0);
    click(1);
    QCOMPARE(calls, 1);
    disconnect(callConnection);
    page->setRadioState(true, true);
    QVERIFY(slot->styleSheet().contains(QStringLiteral("#d84a4a")));
    QCOMPARE(table->viewport()->cursor().shape(), Qt::ArrowCursor);
    QVERIFY(!cqButton->isEnabled() && abort->isEnabled());
    std::optional<ft8::Command::Type> command;
    connect(page, &FtPage::commandRequested, &window, [&](const ft8::Command& request) {
        command = request.type;
    });
    abort->click();
    QVERIFY(command == ft8::Command::Type::Abort);
    page->setRadioState(true, false);
    QVERIFY(slot->styleSheet().isEmpty());
    QVERIFY(cqButton->isEnabled());

    onlyCq->setChecked(true);
    QVERIFY(!table->isRowHidden(0));
    QVERIFY(table->isRowHidden(1));

    onlyCq->setChecked(false);
    auto* activity = page->findChild<QPlainTextEdit*>(QStringLiteral("ftActivity"));
    QVERIFY(activity);
    callsign->setText(QStringLiteral("K1ABC"));
    for (int i = 0; i < 80; ++i) {
        page->updateFt({{directed}, {}});
    }
    for (auto* scrollbar : {table->verticalScrollBar(), activity->verticalScrollBar()}) {
        QTRY_VERIFY(scrollbar->maximum() > 0);
        scrollbar->setValue(0);
    }
    page->updateFt({{directed}, {}});
    QTRY_COMPARE(table->verticalScrollBar()->value(), table->verticalScrollBar()->maximum());
    QTRY_COMPARE(activity->verticalScrollBar()->value(), activity->verticalScrollBar()->maximum());
    onlyCq->setChecked(true);

    submode->setCurrentIndex(submode->findData(int(ft8::Mode::FT4)));
    QCOMPARE(table->rowCount(), 0);
    page->updateFt({{cq}, {}});
    QCOMPARE(table->rowCount(), 0); // Late results from the previous decoder mode.
    cq.mode = cq.rx->mode = ft8::Mode::FT4;
    page->updateFt({{cq}, {}});
    QCOMPARE(table->rowCount(), 1);
    const auto screenshots = qEnvironmentVariable("KMDIGI_TEST_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/ft4-8.png")));
    }

    selector->setCurrentIndex(selector->findData(QStringLiteral("rtty")));
    QTRY_VERIFY(!page->isVisible());
    QVERIFY(waterfallId->isEnabled() && waterfallId->isVisible());
    QCOMPARE(waterfall->parentWidget()->parentWidget(), window.centralWidget());
}

void Integration::ftTransmitWithoutArming()
{
    AudioInterface audio(nullptr);
    FtModem modem(audio, {QStringLiteral("K1ABC"), QStringLiteral("FN42"), 1500});
    bool armed = false;
    auto automatic = ft8::AutoMode::Off;
    connect(&modem, &FtModem::updated, this, [&](const FtUpdate& update) {
        for (const auto& event : update.events) {
            if (event.type == ft8::Event::Type::StateChanged) {
                armed = event.armed;
                automatic = event.automatic;
            }
        }
    });
    modem.enable({0, 0, 1, int(ft8::Mode::FT4)});

    ft8::Command answer(ft8::Command::Type::SetAuto);
    answer.automatic = ft8::AutoMode::AnswerCQ;
    modem.command(answer);
    QTRY_VERIFY(armed && automatic == ft8::AutoMode::AnswerCQ);
    modem.stopTransmit();
    QTRY_VERIFY(armed && automatic == ft8::AutoMode::Off);
    modem.command(answer);
    QTRY_VERIFY(armed && automatic == ft8::AutoMode::AnswerCQ);
    modem.disable();
}

void Integration::languageSelection()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-Test"));
    const auto capture = qEnvironmentVariable("KMDIGI_TEST_CAPTURE");
    const auto playback = qEnvironmentVariable("KMDIGI_TEST_PLAYBACK");
    const bool live = !capture.isEmpty() && !playback.isEmpty();
    if (live) {
        QSettings settings;
        settings.setValue(settings::audioCapture, deviceNamePrefix + capture);
        settings.setValue(settings::audioPlayback, deviceNamePrefix + playback);
    } else {
        disableAudioForLayoutTest();
    }

    const QLocale previousLocale;
    const auto restoreLocale = qScopeGuard([&] { QLocale::setDefault(previousLocale); });
    {
        MainWindow window;
        window.show();
        auto* menu = window.findChild<QMenu*>(QStringLiteral("languageMenu"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* pages = window.findChild<QStackedWidget*>();
        auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
        auto* setup = window.findChild<QAction*>(QStringLiteral("audioSetup"));
        auto* sstvSend = window.findChild<QPushButton*>(QStringLiteral("sendButton"));
        auto* waterfallText = window.findChild<QLineEdit*>(QStringLiteral("waterfallText"));
        auto* kgstvCallsign = window.findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
        auto* beaconText = window.findChild<QPlainTextEdit*>(QStringLiteral("pskBakeText"));
        QVERIFY(menu && selector && pages && status && setup && sstvSend && waterfallText && kgstvCallsign && beaconText);

        const auto actions = menu->actions();
        QCOMPARE(actions.size(), 2);
        QCOMPARE(actions[0]->text(), QStringLiteral("Deutsch"));
        QCOMPARE(actions[1]->text(), QStringLiteral("English"));
        QVERIFY(actions[0]->isChecked());
        QCOMPARE(menu->title(), QStringLiteral("&Sprache"));
        const auto initialStatus = live ? QStringLiteral("RTTY bereit")
                                        : QStringLiteral("Mindestens ein Audio-Ein- oder -Ausgang");
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(initialStatus), 7000);

        const auto sstv = selector->findData(QStringLiteral("sstv"));
        const auto waterfall = selector->findData(QStringLiteral("wftext"));
        selector->setCurrentIndex(sstv);
        QTRY_COMPARE(pages->currentIndex(), sstv);
        auto* sstvPage = static_cast<ModePage*>(pages->currentWidget());
        auto* txImage = sstvPage->transmitImage();
        const auto imagePath = config.filePath(QStringLiteral("Testbild.png"));
        QImage picture(40, 30, QImage::Format_RGB32);
        picture.fill(Qt::blue);
        QVERIFY(picture.save(imagePath));
        txImage->load(imagePath);
        QTRY_VERIFY(txImage->ready());
        if (live) {
            QTRY_COMPARE(status->text(), QStringLiteral("SSTV bereit"));
        }
        QCOMPARE(sstvSend->isEnabled(), live);
        waterfallText->setText(QStringLiteral("CQ TEST"));
        kgstvCallsign->setText(QStringLiteral("DL0TEST"));

        setup->trigger();
        auto* dialog = window.findChild<QDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        QCOMPARE(dialog->windowTitle(), QStringLiteral("Audio-Einstellungen"));
        const auto devices = dialog->findChildren<QComboBox*>();
        QCOMPARE(devices.size(), 2);
        QCOMPARE(devices[0]->itemText(0), QStringLiteral("Systemstandard"));
        devices[0]->setCurrentIndex(0);
        OverlayEditor overlay(picture, {}, &window);
        overlay.show();
        auto* ownCall = overlay.findChild<QLineEdit*>(QStringLiteral("overlayOwnCall"));
        auto* overlayApply = overlay.findChild<QPushButton*>(QStringLiteral("overlayApply"));
        QVERIFY(ownCall && overlayApply);
        ownCall->setText(QStringLiteral("DL0TEST"));
        QSignalSpy modeChanges(&window, &MainWindow::modeRequested);
        QSignalSpy audioStarts(&window, &MainWindow::audioStartRequested);

        actions[1]->trigger();
        QTRY_COMPARE(menu->title(), QStringLiteral("&Language"));
        QVERIFY(actions[1]->isChecked());
        QCOMPARE(selector->itemText(waterfall), QStringLiteral("Waterfall Text"));
        QCOMPARE(selector->currentIndex(), sstv);
        QCOMPARE(pages->currentWidget(), sstvPage);
        QCOMPARE(sstvSend->text(), QStringLiteral("Transmit"));
        QCOMPARE(txImage->sourceFile(), imagePath);
        QVERIFY(txImage->ready());
        QCOMPARE(waterfallText->text(), QStringLiteral("CQ TEST"));
        QCOMPARE(kgstvCallsign->text(), QStringLiteral("DL0TEST"));
        QCOMPARE(kgstvCallsign->placeholderText(), QStringLiteral("Callsign"));
        QCOMPARE(beaconText->accessibleName(), QStringLiteral("Beacon text"));
        QVERIFY(status->text().contains(live ? QStringLiteral("SSTV ready")
                                             : QStringLiteral("Enable at least one audio direction")));
        QCOMPARE(sstvSend->isEnabled(), live);
        QCOMPARE(dialog->windowTitle(), QStringLiteral("Audio Settings"));
        QCOMPARE(overlay.windowTitle(), QStringLiteral("Text overlay for the transmit image"));
        QCOMPARE(overlayApply->text(), QStringLiteral("Apply"));
        QCOMPARE(ownCall->text(), QStringLiteral("DL0TEST"));
        QCOMPARE(devices[0]->currentText(), QStringLiteral("System default"));
        QVERIFY(modeChanges.isEmpty());
        QVERIFY(audioStarts.isEmpty());
        QCOMPARE(QSettings{}.value(settings::language).toString(), QStringLiteral("en"));

        QDialogButtonBox standardButtons(QDialogButtonBox::Cancel);
        actions[0]->trigger();
        QTRY_COMPARE(menu->title(), QStringLiteral("&Sprache"));
        QCOMPARE(sstvSend->text(), QStringLiteral("Senden"));
        QCOMPARE(sstvSend->isEnabled(), live);
        QCOMPARE(txImage->sourceFile(), imagePath);
        QCOMPARE(dialog->windowTitle(), QStringLiteral("Audio-Einstellungen"));
        QCOMPARE(overlay.windowTitle(), QStringLiteral("Textoverlay für das Sendebild"));
        QCOMPARE(overlayApply->text(), QStringLiteral("Übernehmen"));
        QCOMPARE(ownCall->text(), QStringLiteral("DL0TEST"));
        auto cancel = standardButtons.button(QDialogButtonBox::Cancel)->text();
        QCOMPARE(cancel.remove(QLatin1Char('&')), QStringLiteral("Abbrechen"));
        QCOMPARE(translateModuleMessage("RTTY-Sendepuffer voll."), QStringLiteral("RTTY-Sendepuffer voll."));
        QCOMPARE(QSettings{}.value(settings::language).toString(), QStringLiteral("de"));

        overlay.reject();
        dialog->reject();
        actions[1]->trigger();
        QTRY_COMPARE(menu->title(), QStringLiteral("&Language"));
    }

    MainWindow window;
    auto* menu = window.findChild<QMenu*>(QStringLiteral("languageMenu"));
    QVERIFY(menu);
    QCOMPARE(menu->title(), QStringLiteral("&Language"));
    QVERIFY(menu->actions()[1]->isChecked());
}

void Integration::mmBakeDatagrams()
{
    using namespace kmmmbake::wire;
    const auto& mode = *findMode(QStringLiteral("mmbake"));
    std::unique_ptr<ModePage> page(mode.makePage(nullptr));
    page->show();

    auto* cw = page->findChild<QPlainTextEdit*>(QStringLiteral("mmBakeCw"));
    auto* dx = page->findChild<QPlainTextEdit*>(QStringLiteral("mmBakeDx"));
    auto* bulletin = page->findChild<QPlainTextEdit*>(QStringLiteral("mmBakeBulletin"));
    auto* enlarge = page->findChild<QPushButton*>(QStringLiteral("mmBakeEnlargeBulletin"));
    auto* plot = page->spectrumSidePanel();
    QVERIFY(cw && dx && bulletin && enlarge && plot);
    QVERIFY(!enlarge->isEnabled());

    page->receive("CW_SKIMMER\nDL1TEST");
    page->receive("CW_SKIMMER\nDL2TEST");
    page->receive("DX_CLUSTER\nVK9TEST");
    QCOMPARE(cw->toPlainText(), QStringLiteral("DL1TEST\nDL2TEST"));
    QCOMPARE(dx->toPlainText(), QStringLiteral("VK9TEST"));

    // A new bulletin appears only after all parts arrive, including split UTF-8.
    page->receive("BULLETIN 1 1 1\nBisheriges Bulletin");
    const auto previous = bulletin->toPlainText();
    QCOMPARE(previous, QStringLiteral("Bisheriges Bulletin"));
    page->receive("BULLETIN 2 2 2\n\xBC" "ße");
    page->receive("BULLETIN 2 2 2\n\xBC" "ße");
    QCOMPARE(bulletin->toPlainText(), previous);
    page->receive("BULLETIN 2 1 2\nGr\xC3");
    QCOMPARE(bulletin->toPlainText(), QStringLiteral("Grüße"));
    enlarge->click();
    auto* reader = page->findChild<QDialog*>(QStringLiteral("mmBakeBulletinDialog"));
    QVERIFY(reader && reader->isVisible());
    auto* enlarged = reader->findChild<QPlainTextEdit*>(QStringLiteral("mmBakeEnlargedBulletin"));
    QVERIFY(enlarged);
    QCOMPARE(enlarged->toPlainText(), bulletin->toPlainText());
    page->receive("BULLETIN 1 1 1\nVerspätetes Paket");
    QCOMPARE(bulletin->toPlainText(), QStringLiteral("Grüße"));

    QByteArray iq(constellationHeaderBytes + constellationPointBytes, '\0');
    std::copy_n(constellationMagic, 4, iq.data());
    iq[8] = 1;
    qToLittleEndian<qint16>(constellationScale, iq.data() + constellationHeaderBytes);
    qToLittleEndian<qint16>(-constellationScale, iq.data() + constellationHeaderBytes + 2);
    page->receive(iq.chopped(1));
    QCOMPARE(plot->accessibleDescription(), QStringLiteral("Warte auf Empfang"));
    page->receive(iq);
    QCOMPARE(plot->accessibleDescription(), QStringLiteral("Synchronisiert"));
    QTRY_COMPARE(plot->accessibleDescription(), QStringLiteral("Warte auf Empfang"));

    page->receive("BULLETIN 3 1 2\nUnvollständig");
    page->resetReceive();
    page->receive("BULLETIN 1 1 1\nNeue Empfangssitzung");
    QCOMPARE(bulletin->toPlainText(), QStringLiteral("Neue Empfangssitzung"));
    QCOMPARE(enlarged->toPlainText(), QStringLiteral("Grüße"));
}

void Integration::preferences()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-Preferences-Test"));
    disableAudioForLayoutTest();
    {
        QSettings previous;
        previous.setValue(QStringLiteral("mode"), QStringLiteral("sstv"));
        previous.setValue(QStringLiteral("txLevel"), 39);
    }
    {
        MainWindow window;
        window.show();
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* txLevel = window.findChild<QSlider*>(QStringLiteral("txLevel"));
        auto* sstv = window.findChild<QComboBox*>(QStringLiteral("sstvTxMode"));
        auto* callsign = window.findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
        auto* tx = window.findChild<QComboBox*>(QStringLiteral("kgstvTxModulation"));
        auto* rx = window.findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
        auto* low = window.findChild<QSlider*>(QStringLiteral("waterfallMinDb"));
        auto* high = window.findChild<QSlider*>(QStringLiteral("waterfallMaxDb"));
        auto* textRow = window.findChild<QComboBox*>(QStringLiteral("waterfallTextRowMs"));
        auto* textLevel = window.findChild<QSpinBox*>(QStringLiteral("waterfallTextLevel"));
        QVERIFY(selector && txLevel && sstv && callsign && tx && rx && low && high && textRow && textLevel);
        textRow->setCurrentIndex(textRow->findData(160));
        textLevel->setValue(73);
        QCOMPARE(selector->currentData().toString(), QStringLiteral("sstv"));
        QCOMPARE(txLevel->value(), 71);
        QVERIFY(callsign->text().isEmpty());

        QCOMPARE(txLevel->maximum(), 100);
        auto* txValue = window.findChild<QLabel*>(QStringLiteral("txValue"));
        QVERIFY(txValue);
        const auto sliderRect = [&] {
            return QRect(txLevel->mapTo(&window, QPoint{}), txLevel->size());
        };
        txLevel->setValue(0);
        QCoreApplication::processEvents();
        QCOMPARE(txValue->text(), QStringLiteral("0 %"));
        const auto positionAtZero = sliderRect();

        txLevel->setValue(100);
        QCoreApplication::processEvents();
        QCOMPARE(txValue->text(), QStringLiteral("100 %"));
        QCOMPARE(sliderRect(), positionAtZero);
        window.findChild<QCheckBox*>(QStringLiteral("waterfallId"))->setChecked(true);
        sstv->setCurrentIndex(sstv->findData(int(kmsstv::Mode::scottie2)));
        selector->setCurrentIndex(selector->findData(QStringLiteral("kgstv")));
        QTRY_VERIFY(callsign->isVisible());
        callsign->setText(QStringLiteral(" DL0TEST "));
        tx->setCurrentIndex(tx->findData(int(kmkgstv::Mode::fsk4)));
        rx->setCurrentIndex(rx->findData(int(kmkgstv::Mode::msk)));
        low->setValue(-95);
        high->setValue(-31);
    }
    {
        MainWindow window;
        QCOMPARE(window.findChild<QComboBox*>(QStringLiteral("modulSelector"))->currentData().toString(),
                 QStringLiteral("kgstv"));
        QCOMPARE(window.findChild<QSlider*>(QStringLiteral("txLevel"))->value(), 100);
        QVERIFY(window.findChild<QCheckBox*>(QStringLiteral("waterfallId"))->isChecked());
        QCOMPARE(window.findChild<QComboBox*>(QStringLiteral("waterfallTextRowMs"))->currentData().toInt(), 160);
        QCOMPARE(window.findChild<QSpinBox*>(QStringLiteral("waterfallTextLevel"))->value(), 73);
        QCOMPARE(window.findChild<QComboBox*>(QStringLiteral("sstvTxMode"))->currentData().toInt(),
                 int(kmsstv::Mode::scottie2));
        auto* callsign = window.findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
        QCOMPARE(callsign->text(), QStringLiteral("DL0TEST"));
        QCOMPARE(window.findChild<QComboBox*>(QStringLiteral("kgstvTxModulation"))->currentData().toInt(),
                 int(kmkgstv::Mode::fsk4));
        QCOMPARE(window.findChild<QComboBox*>(QStringLiteral("kgstvModulation"))->currentData().toInt(),
                 int(kmkgstv::Mode::msk));
        QCOMPARE(window.findChild<QSlider*>(QStringLiteral("waterfallMinDb"))->value(), -95);
        QCOMPARE(window.findChild<QSlider*>(QStringLiteral("waterfallMaxDb"))->value(), -31);
        callsign->clear();
    }
    {
        QSettings invalid;
        invalid.setValue(QStringLiteral("kgstv/txModulation"), 42);
        const auto rxMode = int(kmkgstv::Mode::msk);
        invalid.setValue(QStringLiteral("waterfall/ranges/kgstv/%1").arg(rxMode), QVariantList{-20, -25});
    }
    MainWindow window;
    QVERIFY(window.findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"))->text().isEmpty());
    QCOMPARE(window.findChild<QComboBox*>(QStringLiteral("kgstvTxModulation"))->currentData().toInt(),
             int(kmkgstv::Mode::msk));
    QCOMPARE(window.findChild<QSlider*>(QStringLiteral("waterfallMinDb"))->value(), -82);
    QCOMPARE(window.findChild<QSlider*>(QStringLiteral("waterfallMaxDb"))->value(), -24);
}

void Integration::waterfallRanges()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-Waterfall-Ranges-Test"));
    disableAudioForLayoutTest();
    {
        QSettings previous;
        previous.setValue(QStringLiteral("waterfall/minDb"), -88);
        previous.setValue(QStringLiteral("waterfall/maxDb"), -28);
    }

    struct Range {
        QString mode;
        int modulation;
        int low;
        int high;
    };
    const Range ranges[]{
        {QStringLiteral("rtty"), 0, -96, -31},
        {QStringLiteral("sstv"), 0, -103, -38},
        {QStringLiteral("wftext"), 0, -76, -20},
        {QStringLiteral("kgstv"), int(kmkgstv::Mode::automatic), -90, -22},
        {QStringLiteral("kgstv"), int(kmkgstv::Mode::msk), -92, -32},
        {QStringLiteral("kgstv"), int(kmkgstv::Mode::fsk4), -87, -33},
        {QStringLiteral("kgstv"), int(kmhsmodem::Mode::apsk8), -83, -23},
        {QStringLiteral("kgstv"), int(kmhsmodem::Mode::qpsk4410), -95, -37},
    };
    for (const bool restore : {false, true}) {
        MainWindow window;
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>();
        auto* modulation = window.findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
        auto* low = window.findChild<QSlider*>(QStringLiteral("waterfallMinDb"));
        auto* high = window.findChild<QSlider*>(QStringLiteral("waterfallMaxDb"));
        QVERIFY(selector && workspace && modulation && low && high);
        if (restore) {
            QCOMPARE(selector->currentData().toString(), QStringLiteral("kgstv"));
            QCOMPARE(modulation->currentData().toInt(), int(kmhsmodem::Mode::qpsk4410));
            QCOMPARE(low->value(), -95);
            QCOMPARE(high->value(), -37);
        }

        for (const auto& range : ranges) {
            const int index = selector->findData(range.mode);
            QVERIFY(index >= 0);
            selector->setCurrentIndex(index);
            QTRY_COMPARE(workspace->currentIndex(), index);
            if (range.mode == QStringLiteral("kgstv")) {
                modulation->setCurrentIndex(modulation->findData(range.modulation));
            }
            QCOMPARE(low->value(), restore ? range.low : -88);
            QCOMPARE(high->value(), restore ? range.high : -28);
            if (!restore) {
                low->setValue(range.low);
                high->setValue(range.high);
            }
        }

        const int rtty = selector->findData(QStringLiteral("rtty"));
        selector->setCurrentIndex(rtty);
        QTRY_COMPARE(workspace->currentIndex(), rtty);
        QCOMPARE(low->value(), -96);
        QCOMPARE(high->value(), -31);
        const int kgstv = selector->findData(QStringLiteral("kgstv"));
        selector->setCurrentIndex(kgstv);
        QTRY_COMPARE(workspace->currentIndex(), kgstv);
        QCOMPARE(low->value(), -95);
        QCOMPARE(high->value(), -37);
    }
}

void Integration::sstvPreviewAndReceiveEnd()
{
    std::unique_ptr<ModePage> page(sstvMode().makePage(nullptr));
    page->resize(800, 500);
    page->show();
    const auto images = page->findChildren<QFrame*>(QStringLiteral("imageView"));
    QCOMPARE(images.size(), 2);
    auto* txImage = images.front();
    auto* txInfo = page->findChild<QLabel*>(QStringLiteral("sstvTxInfo"));
    auto* rxInfo = page->findChild<QLabel*>(QStringLiteral("sstvRxInfo"));
    auto* send = page->findChild<QPushButton*>(QStringLiteral("sendButton"));
    QVERIFY(txInfo && rxInfo && send);

    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto imagePath = files.filePath(QStringLiteral("Vorschau-Größe.data"));
    QImage image(160, 60, QImage::Format_RGB32);
    const QColor color(190, 48, 78);
    image.fill(color);
    QVERIFY(image.save(imagePath, "PNG"));

    const auto dropFile = [txImage](const QString& path) {
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(txImage, &enter);
        QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(txImage, &drop);
        return enter.isAccepted() && drop.isAccepted();
    };

    // Qt can load the selected image before any audio device is started.
    QVERIFY(!send->isEnabled());
    QVERIFY(dropFile(imagePath));
    QTRY_COMPARE_WITH_TIMEOUT(txInfo->text(), QStringLiteral("Vorschau-Größe.data"), 3000);
    QVERIFY(!send->isEnabled());

    const auto displayed = txImage->grab().toImage();
    QCOMPARE(displayed.pixelColor(displayed.width() / 2, displayed.height() / 2), color);

    const auto initialWidth = txImage->width();
    page->resize(1400, 330);
    QTRY_VERIFY(txImage->width() > initialWidth);
    const auto widePreview = txImage->grab().toImage();
    QCOMPARE(widePreview.pixelColor(widePreview.width() / 6, widePreview.height() / 2), color);

    page->setRadioState(true, false);
    QVERIFY(send->isEnabled());
    QVERIFY(dropFile(files.filePath(QStringLiteral("fehlt.png"))));
    QTRY_VERIFY_WITH_TIMEOUT(txInfo->text().contains(QStringLiteral("Bild konnte nicht vorbereitet werden")), 3000);
    QVERIFY(send->isEnabled());
    QSignalSpy selected(page.get(), &ModePage::startRequested);
    send->click();
    QCOMPARE(selected.size(), 1);
    QCOMPARE(selected.first().at(0).toString(), imagePath);

    QByteArray message("KSST", 4);
    message.resize(kmsstv::imageHeaderBytes);
    std::fill(message.begin() + 4, message.end(), '\0');
    message[4] = 1;
    message[5] = static_cast<char>(kmsstv::ImageMessageType::begin);
    message[6] = static_cast<char>(kmsstv::Mode::martin2);
    message[7] = char(kmsstv::image_wire::partialFlag);
    message[8] = 1;
    page->receive(message);
    QCOMPARE(rxInfo->text(), QStringLiteral("Martin 2 · Sync 0 / 0"));
    message[5] = static_cast<char>(kmsstv::ImageMessageType::end);
    page->receive(message);
    QCOMPARE(rxInfo->text(), QStringLiteral("Martin 2 · Sync 0 / 0"));
}

void Integration::receivedImages()
{
    QTemporaryDir uniqueName;
    QVERIFY(uniqueName.isValid());
    const auto applicationName = QCoreApplication::applicationName();
    const QLocale locale;
    QCoreApplication::setApplicationName(QFileInfo(uniqueName.path()).fileName());
    const auto restore = qScopeGuard([&] {
        QCoreApplication::setApplicationName(applicationName);
        QLocale::setDefault(locale);
    });
    const auto dataPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QVERIFY(!dataPath.isEmpty() && !QFileInfo::exists(dataPath));
    const auto cleanup = qScopeGuard([&] { QDir(dataPath).removeRecursively(); });
    disableAudioForLayoutTest();
    MainWindow window;
    auto* action = window.findChild<QAction*>(QStringLiteral("openReceivedImages"));
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* pages = window.findChild<QStackedWidget*>();
    QVERIFY(action && selector && pages);
    const QDir directory(QDir(dataPath).filePath(QStringLiteral("Empfangsbilder")));
    QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "recordOpenedFolder");
    const auto unsetHandler = qScopeGuard([] { QDesktopServices::unsetUrlHandler(QStringLiteral("file")); });
    action->trigger();
    QCOMPARE(openedFolder_.toLocalFile(), directory.path());
    QVERIFY(directory.exists());

    auto* sstv = static_cast<ModePage*>(pages->widget(selector->findData(QStringLiteral("sstv"))));
    auto* kgstv = static_cast<ModePage*>(pages->widget(selector->findData(QStringLiteral("kgstv"))));
    QVERIFY(sstv && kgstv);
    const auto pictures = [&directory](const QString& pattern = QStringLiteral("*.png")) {
        return directory.entryList({pattern}, QDir::Files);
    };

    QByteArray line(kmsstv::maxImageDatagramBytes, '\0');
    std::memcpy(line.data(), "KSST\1", 5);
    line[5] = char(kmsstv::ImageMessageType::line);
    line[6] = char(kmsstv::Mode::scottie1);
    line[8] = 1;
    std::fill(line.begin() + kmsstv::imageHeaderBytes, line.end(), char(90));
    auto sstvEnd = line.left(kmsstv::imageHeaderBytes);
    sstvEnd[5] = char(kmsstv::ImageMessageType::end);
    sstv->receive(line);
    sstv->receive(sstvEnd);
    QVERIFY(pictures().isEmpty());
    line[8] = sstvEnd[8] = 2;
    for (int row = 0; row < kmsstv::imageHeight; ++row) {
        line[7] = row < 3 ? '\0' : char(kmsstv::image_wire::synchronizedFlag);
        qToLittleEndian<quint16>(row, line.data() + 16);
        sstv->receive(line);
    }
    QVERIFY(pictures().isEmpty());
    sstv->receive(sstvEnd);
    sstv->receive(sstvEnd);
    const auto sstvFiles = pictures(QStringLiteral("SSTV_*.png"));
    QCOMPARE(sstvFiles.size(), 1);
    const QImage sstvImage(directory.filePath(sstvFiles.first()));
    QCOMPARE(sstvImage.size(), QSize(kmsstv::imageWidth, kmsstv::imageHeight));
    QCOMPARE(sstvImage.pixelColor(0, sstvImage.height() - 1), QColor(90, 90, 90));

    QByteArray tile(kmkgstv::maxImageDatagramBytes, '\0');
    std::memcpy(tile.data(), "KGST\1", 5);
    tile[5] = char(kmkgstv::ImageMessageType::tile);
    tile[6] = char(kmkgstv::Mode::msk);
    tile[11] = 1;
    std::fill(tile.begin() + kmkgstv::imageHeaderBytes, tile.end(), char(180));
    auto kgstvEnd = tile.left(kmkgstv::imageHeaderBytes);
    kgstvEnd[5] = char(kmkgstv::ImageMessageType::end);
    qToBigEndian<quint16>(kmkgstv::tileCount, kgstvEnd.data() + 14);
    for (int index = 0; index < kmkgstv::tileCount; ++index) {
        tile[12] = char(index % kmkgstv::tileColumns);
        tile[13] = char(index / kmkgstv::tileColumns);
        qToBigEndian<quint16>(index + 1, tile.data() + 14);
        if (index == kmkgstv::tileCount - 1) {
            kgstv->receive(kgstvEnd);
            QCOMPARE(pictures().size(), 1);
        }
        kgstv->receive(tile);
    }
    kgstv->receive(kgstvEnd);
    const auto kgstvFiles = pictures(QStringLiteral("KG-STV_*.png"));
    QCOMPARE(kgstvFiles.size(), 1);
    const QImage kgstvImage(directory.filePath(kgstvFiles.first()));
    QCOMPARE(kgstvImage.size(), QSize(kmkgstv::imageWidth, kmkgstv::imageHeight));
    QCOMPARE(kgstvImage.pixelColor(kgstvImage.width() - 1, kgstvImage.height() - 1), QColor(180, 180, 180));
}

void Integration::textOverlay()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, files.path());
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-Overlay-Test"));
    disableAudioForLayoutTest();
    const auto path = files.filePath(QStringLiteral("Original.png"));
    const QColor sourceColor(190, 48, 78);
    QImage original(120, 180, QImage::Format_RGB32);
    original.fill(sourceColor);
    QVERIFY(original.save(path));

    QString output;
    {
        MainWindow window;
        window.show();
        auto* action = window.findChild<QAction*>(QStringLiteral("editTextOverlay"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>();
        QVERIFY(action && selector && workspace);
        QCOMPARE(selector->currentData().toString(), QStringLiteral("rtty"));
        QVERIFY(!action->isEnabled());

        for (const auto& mode : {QStringLiteral("sstv"), QStringLiteral("kgstv")}) {
            const bool sstv = mode == QStringLiteral("sstv");
            selector->setCurrentIndex(selector->findData(mode));
            auto* send = window.findChild<QPushButton*>(sstv ? QStringLiteral("sendButton")
                                                             : QStringLiteral("kgstvSendButton"));
            auto* label = window.findChild<QLabel*>(sstv ? QStringLiteral("sstvTxInfo")
                                                        : QStringLiteral("kgstvTxInfo"));
            QVERIFY(send && label);
            QTRY_VERIFY(send->isVisible());
            QVERIFY(!action->isEnabled());

            auto* page = static_cast<ModePage*>(workspace->currentWidget());
            auto* image = page->transmitImage();
            QVERIFY(image);
            image->load(path);
            QTRY_VERIFY(action->isEnabled());
            if (!sstv) {
                auto* callsign = page->findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
                QVERIFY(callsign);
                callsign->setText(QStringLiteral("DL0TEST"));
            }

            QSignalSpy sendRequested(page, &ModePage::startRequested);
            page->setRadioState(true, false);
            QVERIFY(send->isEnabled());
            send->click();
            QCOMPARE(sendRequested.size(), 1);
            QCOMPARE(sendRequested.takeFirst().at(0).toString(), path);

            const auto edit = [&](const QString& text, bool apply) {
                bool edited = false;
                QTimer::singleShot(0, &window, [&] {
                    auto* dialog = window.findChild<OverlayEditor*>();
                    if (!dialog) {
                        return;
                    }
                    auto* field = dialog->findChild<QLineEdit*>(QStringLiteral("overlayOwnCall"));
                    if (!field) {
                        dialog->reject();
                        return;
                    }
                    field->setText(text);
                    auto* preview = dialog->findChild<QWidget*>(QStringLiteral("overlayPreview"));
                    if (!preview) {
                        dialog->reject();
                        return;
                    }
                    QTest::keyClick(preview, Qt::Key_Right, Qt::ShiftModifier);
                    const auto& layer = dialog->overlay().layers.front();
                    edited = text.trimmed().isEmpty() || layer.position.x() > 12. / 320;
                    if (apply) {
                        dialog->close(); // Closing via the title bar also applies the overlay.
                    } else {
                        dialog->reject();
                    }
                });
                action->trigger();
                return edited;
            };

            QVERIFY(edit(QStringLiteral("DL0TEST"), false));
            QCOMPARE(image->file(), path);
            QVERIFY(edit(QStringLiteral("DL0TEST"), true));
            output = image->file();
            QVERIFY(output != path);
            QCOMPARE(label->text(), QFileInfo(output).fileName());
            QCOMPARE(label->toolTip(), output);
            QVERIFY(edit(QStringLiteral("Abbrechen"), false));
            QCOMPARE(image->file(), output);

            const QImage overlayImage(output);
            const auto expectedSize = sstv ? QSize(kmsstv::imageWidth, kmsstv::imageHeight)
                                           : QSize(kmkgstv::imageWidth, kmkgstv::imageHeight);
            QCOMPARE(overlayImage.size(), expectedSize);
            const QColor background = sstv ? QColor(Qt::white) : sourceColor;
            QCOMPARE(overlayImage.pixelColor(0, expectedSize.height() / 2), background);
            bool foundGlyph = false;
            for (int y = 12; y < 45; ++y) {
                for (int x = 12; x < 50; ++x) {
                    foundGlyph |= overlayImage.pixelColor(x, y) == QColor(Qt::black);
                }
            }
            QVERIFY(foundGlyph);
            QCOMPARE(QImage(path), original);

            page->setRadioState(true, false);
            QVERIFY(send->isEnabled());
            send->click();
            QCOMPARE(sendRequested.size(), 1);
            QCOMPARE(sendRequested.takeFirst().at(0).toString(), output);
            QVERIFY(edit(QStringLiteral("   "), true));
            QCOMPARE(image->file(), path);
            QTRY_VERIFY(!QFileInfo::exists(output));

            QVERIFY(edit(QStringLiteral("CQ"), true));
            output = image->file();
            QVERIFY(QFileInfo::exists(output));
            if (sstv) {
                image->load(path);
                QTRY_COMPARE(image->file(), path);
                QVERIFY(!QFileInfo::exists(output));
            }
        }
        selector->setCurrentIndex(selector->findData(QStringLiteral("rtty")));
        QTRY_VERIFY(!action->isEnabled());
    }
    QVERIFY(!QFileInfo::exists(output));
}

void Integration::overlayPresets()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, files.path());
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-Overlay-Presets-Test"));
    disableAudioForLayoutTest();
    const auto path = files.filePath(QStringLiteral("Original.png"));
    QImage original(320, 256, QImage::Format_RGB32);
    original.fill(QColor(90, 120, 130));
    QVERIFY(original.save(path));

    const QStringList texts{QStringLiteral("DL0TEST"), QStringLiteral("DJ0CALL"), QStringLiteral("CQ"),
                            QStringLiteral("Guten Abend"), QStringLiteral("59 in JN58"),
                            QStringLiteral("Danke fürs QSO"), QStringLiteral("73")};
    const auto fieldName = [](int i) {
        if (i == 0) {
            return QStringLiteral("overlayOwnCall");
        }
        if (i == 1) {
            return QStringLiteral("overlayOtherCall");
        }
        return QStringLiteral("overlayFreeText%1").arg(i - 1);
    };
    const auto runEditor = [](MainWindow& window, QAction& action, auto edit, bool accept) {
        bool success = false;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &window, [&] {
            if (auto* dialog = window.findChild<OverlayEditor*>()) {
                success = edit(*dialog);
                dialog->done(success && accept ? QDialog::Accepted : QDialog::Rejected);
            }
        });
        timer.start(0);
        action.trigger();
        return success;
    };
    QPointF savedPosition;
    {
        MainWindow window;
        auto* action = window.findChild<QAction*>(QStringLiteral("editTextOverlay"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>();
        QVERIFY(action && selector && workspace);
        window.show();
        selector->setCurrentIndex(selector->findData(QStringLiteral("sstv")));

        auto* send = window.findChild<QPushButton*>(QStringLiteral("sendButton"));
        QVERIFY(send);
        QTRY_VERIFY(send->isVisible());
        auto* page = static_cast<ModePage*>(workspace->currentWidget());
        auto* choice = page->findChild<QComboBox*>(QStringLiteral("overlayTextSlot"));
        QVERIFY(choice);
        QCOMPARE(choice->count(), 6);
        QVERIFY(!choice->isEnabled());

        auto* image = page->transmitImage();
        image->load(path);
        QTRY_VERIFY(choice->isEnabled());
        QCOMPARE(choice->currentIndex(), 0);
        QVERIFY(runEditor(window, *action, [&](OverlayEditor& dialog) {
            for (int i = 0; i < texts.size(); ++i) {
                auto* field = dialog.findChild<QLineEdit*>(fieldName(i));
                if (!field) {
                    return false;
                }
                field->setText(texts[i]);
            }
            QFocusEvent focus(QEvent::FocusIn, Qt::MouseFocusReason);
            QCoreApplication::sendEvent(dialog.findChild<QLineEdit*>(fieldName(3)), &focus);
            auto* font = dialog.findChild<QComboBox*>(QStringLiteral("overlayFont"));
            auto* size = dialog.findChild<QSpinBox*>(QStringLiteral("overlaySize"));
            auto* bold = dialog.findChild<QCheckBox*>(QStringLiteral("overlayBold"));
            auto* preview = dialog.findChild<QWidget*>(QStringLiteral("overlayPreview"));
            if (!font || !size || !bold || !preview || dialog.overlay().selected != 1) {
                return false;
            }
            font->setCurrentIndex(2);
            size->setValue(31);
            bold->setChecked(false);
            QTest::keyClick(preview, Qt::Key_Right, Qt::ShiftModifier);
            QTest::keyClick(preview, Qt::Key_Up);
            savedPosition = dialog.overlay().layers[2].position;
            return savedPosition.x() > 12. / 320 && savedPosition.y() < 218. / 256;
        }, true));
        QCOMPARE(choice->currentIndex(), 2);
        QVERIFY(choice->toolTip().contains(texts[3]));
        const QImage second(image->file());
        QVERIFY(!second.isNull());

        choice->setCurrentIndex(5);
        const auto fifthPath = image->file();
        const QImage fifth(fifthPath);
        QVERIFY(!fifth.isNull());
        QVERIFY(second != fifth);
        const QRect callsigns(0, 0, 320, 130);
        QCOMPARE(second.copy(callsigns), fifth.copy(callsigns));
        QVERIFY(choice->toolTip().contains(texts[6]));

        page->setRadioState(true, true);
        QVERIFY(!choice->isEnabled());
        page->setRadioState(true, false);
        QVERIFY(choice->isEnabled());
        QSignalSpy sent(page, &ModePage::startRequested);
        QVERIFY(send->isEnabled());
        send->click();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.takeFirst().at(0).toString(), fifthPath);

        choice->setCurrentIndex(2);
        QCOMPARE(QImage(image->file()), second);
        choice->setCurrentIndex(5);
        choice->setCurrentIndex(0);
        QCOMPARE(image->file(), path);
    }
    {
        MainWindow window;
        auto* action = window.findChild<QAction*>(QStringLiteral("editTextOverlay"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>();
        QVERIFY(action && selector && workspace);
        window.show();
        selector->setCurrentIndex(selector->findData(QStringLiteral("kgstv")));
        QTRY_VERIFY(window.findChild<QPushButton*>(QStringLiteral("kgstvSendButton"))->isVisible());

        auto* page = static_cast<ModePage*>(workspace->currentWidget());
        auto* choice = page->findChild<QComboBox*>(QStringLiteral("overlayTextSlot"));
        auto* image = page->transmitImage();
        QVERIFY(choice && image);
        image->load(path);
        QTRY_VERIFY(choice->isEnabled());
        QCOMPARE(choice->currentIndex(), 0);
        QCOMPARE(image->file(), path);
        QVERIFY(runEditor(window, *action, [&](OverlayEditor& dialog) {
            for (int i = 0; i < texts.size(); ++i) {
                const auto* field = dialog.findChild<QLineEdit*>(fieldName(i));
                if (!field || field->text() != texts[i]) {
                    return false;
                }
            }
            const auto& overlay = dialog.overlay();
            const auto& layer = overlay.layers[2];
            return overlay.selected == 4 && layer.font == 2 && layer.size == 31 && !layer.bold &&
                   qFuzzyCompare(layer.position.x(), savedPosition.x()) &&
                   qFuzzyCompare(layer.position.y(), savedPosition.y());
        }, false));
        QCOMPARE(choice->currentIndex(), 0);
        choice->setCurrentIndex(5);
        QVERIFY(!QImage(image->file()).isNull());
        QVERIFY(image->file() != path);
        QVERIFY(choice->toolTip().contains(texts[6]));
    }
}

void Integration::playbackLevelLimits()
{
    const auto kgstv = QStringLiteral("kgstv");
    QCOMPARE(playbackLevelAtFullScale(kgstv, int(kmhsmodem::Mode::apsk8)), 250);
    QCOMPARE(playbackLevelAtFullScale(kgstv, int(kmhsmodem::Mode::qpsk4410)), 250);
    QCOMPARE(playbackLevelAtFullScale(kgstv, int(kmkgstv::Mode::msk)), 140);
    QCOMPARE(playbackLevelAtFullScale(kgstv, int(kmkgstv::Mode::fsk4)), 140);
    QCOMPARE(playbackLevelAtFullScale(QStringLiteral("rtty"), 0), 55);
    QCOMPARE(playbackLevelAtFullScale(QStringLiteral("sstv"), int(kmsstv::Mode::martin2)), 55);
}

void Integration::savedHsmodemAudioStartup()
{
    const auto capture = qEnvironmentVariable("KMDIGI_TEST_CAPTURE");
    const auto playback = qEnvironmentVariable("KMDIGI_TEST_PLAYBACK");
    const bool live = !capture.isEmpty() && !playback.isEmpty();
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-HsmodemStartup-Test"));
    {
        QSettings settings;
        settings.setValue(QStringLiteral("mode"), QStringLiteral("kgstv"));
        settings.setValue(QStringLiteral("kgstv/rxModulation"), int(kmhsmodem::Mode::apsk8));
        settings.setValue(QStringLiteral("audio/capture"), live ? deviceNamePrefix + capture : disabledDeviceKey);
        settings.setValue(QStringLiteral("audio/playback"), live ? deviceNamePrefix + playback : disabledDeviceKey);
    }

    QUdpSocket legacyGuiPort;
    QVERIFY(legacyGuiPort.bind(QHostAddress::LocalHost, kmhsmodem::wire::guiPort,
                               QUdpSocket::DontShareAddress));
    QUdpSocket legacyControlPort;
    QVERIFY(legacyControlPort.bind(QHostAddress::LocalHost, kmhsmodem::wire::controlPort,
                                   QUdpSocket::DontShareAddress));
    if (live) {
        MainWindow window;
        window.show();
        auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
        auto* modulation = window.findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
        QVERIFY(status && modulation);
        QCOMPARE(modulation->currentData().toInt(), int(kmhsmodem::Mode::apsk8));
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("KG-STV bereit"), 7000);
        QUdpSocket kgstvControl;
        QVERIFY(kgstvControl.bind(QHostAddress::LocalHost, kmkgstv::wire::controlPort,
                                  QUdpSocket::DontShareAddress));
    }

    QUdpSocket blockedPlayback;
    if (live) {
        QVERIFY(blockedPlayback.bind(QHostAddress::LocalHost, kmaudio::wire::defaultPlaybackPort,
                                     QUdpSocket::DontShareAddress));
    }
    MainWindow window;
    window.show();
    auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
    auto* setup = window.findChild<QAction*>(QStringLiteral("audioSetup"));
    QVERIFY(status && setup);
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("libKMaudio")), 7000);
    QVERIFY(status->text().contains(live ? QString::number(kmaudio::wire::defaultPlaybackPort)
                                         : QStringLiteral("Mindestens ein Audio-Ein- oder -Ausgang muss aktiviert sein")));
    QVERIFY(setup->isEnabled());

    if (live) {
        blockedPlayback.close();
        setup->trigger();
        auto* dialog = window.findChild<QDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(buttons);
        buttons->button(QDialogButtonBox::Ok)->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("KG-STV bereit"), 7000);
    }
}

void Integration::replayWavWithoutAudioDevices()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto path = files.filePath(QStringLiteral("Überflug 1.wav"));
    constexpr int rate = kmaudio::wire::sampleRate, bitSamples = 264;
    QByteArray pcm;
    {
        QDataStream out(&pcm, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        double phase = 0;
        const auto tone = [&](bool mark, int length) {
            for (int i = 0; i < length; ++i) {
                out << qint16(std::lround(12000 * std::sin(phase)));
                phase += 6.283185307179586 * (mark ? 2125 : 2295) / rate;
            }
        };
        tone(true, 12 * bitSamples);
        // Independent ITA2 fixture: LTRS, BYE, carriage return and line feed.
        for (const int code : {31, 25, 21, 1, 8, 2}) {
            tone(false, bitSamples);
            for (int bit = 0; bit < 5; ++bit) {
                tone((code & (1 << bit)) != 0, bitSamples);
            }
            tone(true, 3 * bitSamples / 2);
        }
        tone(true, 4 * bitSamples);
    }
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream out(&file);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + pcm.size());
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(1) << quint32(rate)
            << quint32(2 * rate) << quint16(2) << quint16(16);
        out.writeRawData("data", 4);
        out << quint32(pcm.size());
        QCOMPARE(out.writeRawData(pcm.constData(), pcm.size()), int(pcm.size()));
        QCOMPARE(out.status(), QDataStream::Ok);
    }

    Radio radio;
    QByteArray decoded;
    bool replayEnded = false;
    const auto rtty = QStringLiteral("rtty");
    connect(&radio, &Radio::payloadReceived, &radio, [&](const QString& id, const QByteArray& payload) {
        if (id == rtty) decoded += payload;
    });
    connect(&radio, &Radio::statusChanged, &radio, [&](const UiText& text) {
        replayEnded |= text().contains(QStringLiteral("WAV-Wiedergabe beendet"));
    });
    QSignalSpy state(&radio, &Radio::stateChanged);
    QSignalSpy fileState(&radio, &Radio::audioFileStateChanged);
    QSignalSpy spectrum(&radio, &Radio::spectrumReady);
    radio.selectMode(rtty, false);
    radio.startAudio(disabledDeviceKey, disabledDeviceKey);
    QVERIFY(!state.isEmpty() && !state.last().at(1).toBool());

    QElapsedTimer elapsed;
    elapsed.start();
    radio.replayAudio(path);
    QTRY_VERIFY_WITH_TIMEOUT(!fileState.isEmpty() && fileState.last().at(2).toBool(), 4000);
    QTRY_VERIFY_WITH_TIMEOUT(state.last().at(2).toBool(), 4000);
    QVERIFY(!fileState.last().at(0).toBool() && !fileState.last().at(1).toBool());
    QVERIFY(!state.last().at(3).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(decoded.contains("BYE\r\n"), 6000);
    QVERIFY(!spectrum.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(replayEnded, 4000);
    QVERIFY(elapsed.elapsed() >= pcm.size() * 1000 / (2 * rate) - 100);
    QVERIFY(fileState.last().at(2).toBool());
    QVERIFY(!state.last().at(3).toBool());

    radio.replayAudio(files.filePath(QStringLiteral("Fehlender Überflug.wav")));
    QVERIFY(fileState.last().at(2).toBool());
    QVERIFY(decoded.contains("BYE\r\n"));
    decoded.clear();
    replayEnded = false;
    radio.replayAudio(path);
    QTRY_VERIFY_WITH_TIMEOUT(decoded.contains("BYE\r\n"), 6000);
    QTRY_VERIFY_WITH_TIMEOUT(replayEnded, 4000);

    radio.returnToLiveAudio();
    QVERIFY(!fileState.last().at(2).toBool());
    QVERIFY(!state.last().at(1).toBool());
    radio.shutdown();
}

void Integration::liveAudio()
{
    const auto capture = qEnvironmentVariable("KMDIGI_TEST_CAPTURE");
    const auto playback = qEnvironmentVariable("KMDIGI_TEST_PLAYBACK");
    if (capture.isEmpty() || playback.isEmpty()) {
        QSKIP("Set KMDIGI_TEST_CAPTURE and KMDIGI_TEST_PLAYBACK for a live-device test.");
    }

    QUdpSocket legacyControlPort;
    QVERIFY(legacyControlPort.bind(QHostAddress::LocalHost, kmhsmodem::wire::controlPort,
                                   QUdpSocket::DontShareAddress));
    Radio radio;
    QSignalSpy status(&radio, &Radio::statusChanged);
    QSignalSpy state(&radio, &Radio::stateChanged);
    QSignalSpy spectrum(&radio, &Radio::spectrumReady);
    radio.startAudio(deviceNamePrefix + capture, deviceNamePrefix + playback);
    QVERIFY2(!state.isEmpty() && state.last().at(1).toBool(),
             qPrintable(status.isEmpty() ? QString() : status.last().at(0).value<UiText>()()));
    QTRY_VERIFY_WITH_TIMEOUT(!spectrum.isEmpty() &&
                                 !spectrum.last()[1].value<QVector<float>>().isEmpty(), 3000);
    QCOMPARE(spectrum.last()[1].value<QVector<float>>().size(),
             kmaudio::narrowbandWaterfallBins);

    QTemporaryDir recordingFolder;
    QVERIFY(recordingFolder.isValid());
    QFile recording(recordingFolder.filePath(QStringLiteral("Live-Aufnahme Größe.wav")));
    QSignalSpy fileState(&radio, &Radio::audioFileStateChanged);
    radio.recordAudio(recording.fileName());
    QTRY_VERIFY(!fileState.isEmpty() && fileState.last().at(1).toBool());
    spectrum.clear();
    QTRY_VERIFY_WITH_TIMEOUT(spectrum.size() >= 3, 3000);
    radio.stopAudioRecording();
    QTRY_VERIFY(!fileState.last().at(1).toBool());
    QVERIFY(state.last().at(1).toBool());
    QVERIFY(recording.open(QIODevice::ReadOnly));
    const auto header = recording.read(44);
    QCOMPARE(header.size(), 44);
    QCOMPARE(header.left(4), QByteArray("RIFF"));
    QCOMPARE(header.mid(8, 8), QByteArray("WAVEfmt "));
    QCOMPARE(qFromLittleEndian<quint16>(header.constData() + 20), quint16(1));
    QCOMPARE(qFromLittleEndian<quint16>(header.constData() + 22), quint16(1));
    QCOMPARE(qFromLittleEndian<quint32>(header.constData() + 24), quint32(kmaudio::wire::sampleRate));
    QCOMPARE(qFromLittleEndian<quint16>(header.constData() + 34), quint16(16));
    QCOMPARE(header.mid(36, 4), QByteArray("data"));
    QVERIFY(recording.size() > header.size());
    QCOMPARE(qint64(qFromLittleEndian<quint32>(header.constData() + 40)) + header.size(), recording.size());
    recording.close();

    spectrum.clear();
    radio.selectMode(QStringLiteral("sstv"), true);
    QCOMPARE(state.last().at(0).toString(), QStringLiteral("sstv"));
    QTRY_VERIFY(state.last().at(2).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!spectrum.isEmpty(), 3000);
    QCOMPARE(spectrum.last()[1].value<QVector<float>>(), spectrum.last()[0].value<QVector<float>>());
    spectrum.clear();
    radio.selectMode(QStringLiteral("kgstv"), true);
    QCOMPARE(state.last().at(0).toString(), QStringLiteral("kgstv"));
    QTRY_VERIFY(state.last().at(2).toBool());
    QVERIFY(state.last().at(3).toBool());
    radio.startTransmit(QStringLiteral("kgstv"), {}, 0);
    QVERIFY(!state.last().at(4).toBool());
    for (const auto mode : {int(kmhsmodem::Mode::apsk8), int(kmhsmodem::Mode::qpsk4410),
                            int(kmkgstv::Mode::msk)}) {
        radio.setReceiveMode(QStringLiteral("kgstv"), mode);
        QTRY_VERIFY(state.last().at(2).toBool());
        QVERIFY(state.last().at(1).toBool());
        QCOMPARE(state.last().at(0).toString(), QStringLiteral("kgstv"));
        QUdpSocket kgstvGui;
        QCOMPARE(kgstvGui.bind(QHostAddress::LocalHost, kmkgstv::wire::guiPort, QUdpSocket::DontShareAddress),
                 isHsmodemMode(mode));
    }
    QTRY_VERIFY_WITH_TIMEOUT(!spectrum.isEmpty(), 3000);
    spectrum.clear();
    radio.selectMode(QStringLiteral("rtty"), true);
    QTRY_VERIFY(state.last().at(2).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!spectrum.isEmpty() &&
                                 !spectrum.last()[1].value<QVector<float>>().isEmpty(), 3000);
    QCOMPARE(spectrum.last()[1].value<QVector<float>>().size(), kmaudio::narrowbandWaterfallBins);

    const auto bake = QStringLiteral("pskbake");
    spectrum.clear();
    radio.selectMode(bake, true);
    QTRY_VERIFY(state.last().at(2).toBool());
    QCOMPARE(state.last().at(0).toString(), bake);
    QVERIFY(!state.last().at(3).toBool());
    QTRY_VERIFY(!spectrum.isEmpty());
    QUdpSocket bakeGui;
    QVERIFY(!bakeGui.bind(QHostAddress::LocalHost, kmpskbake::wire::guiPort, QUdpSocket::DontShareAddress));

    const auto waterfallText = QStringLiteral("wftext");
    spectrum.clear();
    radio.selectMode(waterfallText, false);
    QCOMPARE(state.last().at(0).toString(), waterfallText);
    QVERIFY(bakeGui.bind(QHostAddress::LocalHost, kmpskbake::wire::guiPort, QUdpSocket::DontShareAddress));
    QTRY_VERIFY(state.last().at(3).toBool());
    QTRY_VERIFY(!spectrum.isEmpty());
    QCOMPARE(spectrum.last()[1].value<QVector<float>>(), spectrum.last()[0].value<QVector<float>>());
    radio.startWaterfallText(waterfallText, QStringLiteral("A"), 120, 75);
    QVERIFY(state.last().at(4).toBool());
    radio.setSpectrumAveraging(waterfallText, true);
    QTRY_VERIFY_WITH_TIMEOUT(!state.last().at(4).toBool(), 4000);
    QVERIFY(status.last().at(0).value<UiText>()().contains(QStringLiteral("Sendung beendet")));
    radio.startWaterfallText(waterfallText, QStringLiteral("TEST"), 120, 75);
    QVERIFY(state.last().at(4).toBool());
    radio.stopTransmit(waterfallText);
    QTRY_VERIFY(!state.last().at(4).toBool());
    QVERIFY(status.last().at(0).value<UiText>()().contains(QStringLiteral("Sendung gestoppt")));

    radio.applyDevices(deviceNamePrefix + QStringLiteral("missing-test-device"),
                       deviceNamePrefix + playback);
    QTRY_VERIFY(state.last().at(2).toBool());
    QVERIFY(status.last().at(0).value<UiText>()().contains(QStringLiteral("Bisherige Geräte wieder aktiv")));
    radio.shutdown();
    QUdpSocket releasedAudio;
    QVERIFY(releasedAudio.bind(QHostAddress::LocalHost, kmaudio::wire::defaultPlaybackPort,
                               QUdpSocket::DontShareAddress));
    releasedAudio.close();

    radio.selectMode(QStringLiteral("kgstv"), true);
    radio.setReceiveMode(QStringLiteral("kgstv"), int(kmkgstv::Mode::fsk4));
    radio.startAudio(deviceNamePrefix + capture, disabledDeviceKey);
    QTRY_VERIFY(state.last().at(2).toBool());
    QVERIFY(!state.last().at(3).toBool());
    radio.shutdown();
    QVERIFY(releasedAudio.bind(QHostAddress::LocalHost, kmaudio::wire::defaultCapturePort,
                               QUdpSocket::DontShareAddress));
}

void Integration::liveWaterfallId()
{
    const auto capture = qEnvironmentVariable("KMDIGI_TEST_CAPTURE");
    const auto playback = qEnvironmentVariable("KMDIGI_TEST_PLAYBACK");
    if (capture.isEmpty() || playback.isEmpty()) {
        QSKIP("Set KMDIGI_TEST_CAPTURE and KMDIGI_TEST_PLAYBACK for a live-device test.");
    }

    QTemporaryDir files;
    QVERIFY(files.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, files.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-WaterfallId-Test"));
    {
        QSettings config;
        config.setValue(QStringLiteral("mode"), QStringLiteral("sstv"));
        config.setValue(QStringLiteral("audio/capture"), deviceNamePrefix + capture);
        config.setValue(QStringLiteral("audio/playback"), deviceNamePrefix + playback);
    }
    const auto path = files.filePath(QStringLiteral("test.png"));
    QImage image(320, 256, QImage::Format_RGB32);
    image.fill(QColor(190, 48, 78));
    QVERIFY(image.save(path));

    MainWindow window;
    window.show();
    auto* sstvSend = window.findChild<QPushButton*>(QStringLiteral("sendButton"));
    auto* kgstvSend = window.findChild<QPushButton*>(QStringLiteral("kgstvSendButton"));
    auto* waterfallId = window.findChild<QCheckBox*>(QStringLiteral("waterfallId"));
    auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* workspace = window.findChild<QStackedWidget*>();
    QVERIFY(sstvSend && kgstvSend && waterfallId && status && selector && workspace);

    const auto loadImage = [&] {
        auto* page = static_cast<ModePage*>(workspace->currentWidget());
        page->transmitImage()->load(path);
    };
    loadImage();
    waterfallId->click();
    QTRY_VERIFY(sstvSend->isEnabled());
    sstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Wasserfall-ID: KMDIGI SSTV MARTIN1"));
    QVERIFY(!waterfallId->isEnabled());
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("SSTV sendet"), 24000);
    QVERIFY(!waterfallId->isEnabled());
    sstvSend->click();
    QTRY_VERIFY(waterfallId->isEnabled());

    selector->setCurrentIndex(selector->findData(QStringLiteral("kgstv")));
    QTRY_VERIFY(kgstvSend->isVisible());
    auto* rxModulation = window.findChild<QComboBox*>(QStringLiteral("kgstvModulation"));
    QVERIFY(rxModulation && rxModulation->isEnabled());
    rxModulation->setCurrentIndex(rxModulation->findData(int(kmkgstv::Mode::fsk4)));
    loadImage();
    window.findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"))->setText(QStringLiteral("DL0TEST"));
    QTRY_VERIFY(kgstvSend->isEnabled());
    kgstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Wasserfall-ID: KMDIGI KG-STV MSK"));
    QVERIFY(!rxModulation->isEnabled());
    kgstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Sendung gestoppt · KG-STV bereit"));
    QVERIFY(rxModulation->isEnabled());
    QVERIFY(waterfallId->isEnabled() && waterfallId->isChecked());

    rxModulation->setCurrentIndex(rxModulation->findData(int(kmhsmodem::Mode::qpsk4410)));
    QVERIFY(!kgstvSend->isEnabled());
    QTRY_VERIFY(kgstvSend->isEnabled());
    QCOMPARE(selector->currentData().toString(), QStringLiteral("kgstv"));
    kgstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Wasserfall-ID: KMDIGI KG-STV QPSK"));
    kgstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Sendung gestoppt · KG-STV bereit"));
    waterfallId->click();
    kgstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("KG-STV sendet"));
    kgstvSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Sendung gestoppt · KG-STV bereit"));

    selector->setCurrentIndex(selector->findData(QStringLiteral("wftext")));
    auto* text = window.findChild<QLineEdit*>(QStringLiteral("waterfallText"));
    auto* textSend = window.findChild<QPushButton*>(QStringLiteral("waterfallTextSend"));
    QTRY_VERIFY(text->isVisible());
    text->setText(QStringLiteral("A"));
    QTRY_VERIFY(textSend->isEnabled());
    textSend->click();
    QTRY_COMPARE(status->text(), QStringLiteral("Wasserfalltext sendet"));
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith(QStringLiteral("Sendung beendet")), 3000);
}

void Integration::liveRxGain()
{
    const auto capture = qEnvironmentVariable("KMDIGI_TEST_GAIN_CAPTURE");
    const auto playback = qEnvironmentVariable("KMDIGI_TEST_GAIN_PLAYBACK");
    const auto source = qEnvironmentVariable("KMDIGI_TEST_GAIN_SOURCE");
    const auto otherSource = qEnvironmentVariable("KMDIGI_TEST_GAIN_OTHER_SOURCE");
    if (capture.isEmpty() || playback.isEmpty() || source.isEmpty() || otherSource.isEmpty()) {
        QSKIP("Set KMDIGI_TEST_GAIN_* to two dedicated virtual sources for a live mixer test.");
    }

    const auto sourcePercent = [](const QString& name) {
        QProcess pactl;
        pactl.start(QStringLiteral("pactl"),
                    {QStringLiteral("-f"), QStringLiteral("json"), QStringLiteral("list"), QStringLiteral("sources")});
        if (!pactl.waitForFinished(1500) || pactl.exitCode() != 0) {
            return -1;
        }
        const auto sources = QJsonDocument::fromJson(pactl.readAllStandardOutput()).array();
        for (const auto& item : sources) {
            const auto source = item.toObject();
            if (source.value(QStringLiteral("name")).toString() != name) {
                continue;
            }
            const auto volume = source.value(QStringLiteral("volume")).toObject();
            int maxValue = -1;
            for (auto channel = volume.constBegin(); channel != volume.constEnd(); ++channel) {
                const auto value = channel.value().toObject().value(QStringLiteral("value")).toInt(-1);
                maxValue = std::max(maxValue, value);
            }
            if (maxValue >= 0) {
                return int(std::lround(maxValue * 100.0 / 65536.0));
            }
        }
        return -1;
    };

    const int initial = sourcePercent(source);
    const int otherInitial = sourcePercent(otherSource);
    QVERIFY(initial > 0 && initial <= 100);
    QVERIFY(otherInitial >= 0);
    QVERIFY(source != otherSource);
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi-RxGain-Test"));
    QSettings settings;
    settings.setValue(QStringLiteral("audio/capture"), deviceNamePrefix + capture);
    settings.setValue(QStringLiteral("audio/playback"), deviceNamePrefix + playback);
    settings.sync();

    MainWindow window;
    window.show();
    auto* gain = window.findChild<QSlider*>(QStringLiteral("rxLevel"));
    QVERIFY(gain);
    QVERIFY(!gain->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(gain->isEnabled(), 4000);
    QCOMPARE(gain->value(), initial);
    QVERIFY(gain->toolTip().contains(capture));

    const int requested = initial == 41 ? 57 : 41;
    gain->setSliderDown(true);
    gain->setSliderPosition(requested);
    QTRY_COMPARE_WITH_TIMEOUT(sourcePercent(source), requested, 3000);
    QVERIFY(gain->isSliderDown());
    gain->setSliderPosition(72);
    QTRY_COMPARE_WITH_TIMEOUT(sourcePercent(source), 72, 3000);
    QVERIFY(gain->isSliderDown());
    gain->setSliderDown(false);
    QCOMPARE(gain->value(), 72);
    QCOMPARE(sourcePercent(otherSource), otherInitial);

    QCOMPARE(QProcess::execute(QStringLiteral("pactl"),
                               {QStringLiteral("set-source-volume"), source, QStringLiteral("64%")}), 0);
    QTRY_COMPARE_WITH_TIMEOUT(gain->value(), 64, 3000);
    QCOMPARE(sourcePercent(otherSource), otherInitial);
}

} // namespace

QTEST_MAIN(Integration)
#include "integration.moc"
