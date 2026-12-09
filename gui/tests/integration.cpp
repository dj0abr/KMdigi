#include "hsmodem_jpeg.hpp"
#include "image_view.hpp"
#include "language.hpp"
#include "modes.hpp"
#include "radio.hpp"
#include "sat_map_page.hpp"
#include "satellite_filters.hpp"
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
#include <sattracker/tracker.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDataStream>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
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
#include <QNetworkProxy>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QScrollBar>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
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

QDialog* openSetupDialog(MainWindow& window)
{
    auto* setup = window.findChild<QAction*>(QStringLiteral("openSetup"));
    if (!setup || !setup->isEnabled()) {
        return nullptr;
    }
    setup->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("setupDialog"));
    return dialog && dialog->isVisible() && dialog->isModal() ? dialog : nullptr;
}

void selectSetupTab(QDialog& dialog, const QWidget& field)
{
    auto* tabs = dialog.findChild<QTabWidget*>(QStringLiteral("setupTabs"));
    QVERIFY(tabs);
    for (int index = 0; index < tabs->count(); ++index) {
        if (tabs->widget(index)->isAncestorOf(&field)) {
            tabs->setCurrentIndex(index);
            return;
        }
    }
    QFAIL("Setup field has no tab");
}

bool bindLoopback(QUdpSocket& socket)
{
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (!socket.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)) {
            return false;
        }
        const auto port = socket.localPort();
        if (port != Radio::defaultSdrUdpPort &&
            (port < kmaudio::wire::defaultCapturePort || port > kmmmbake::wire::guiPort)) {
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

const QByteArray satTrackerCsvHeader =
    "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,"
    "ARG_OF_PERICENTER,MEAN_ANOMALY,EPHEMERIS_TYPE,CLASSIFICATION_TYPE,NORAD_CAT_ID,"
    "ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,MEAN_MOTION_DOT,MEAN_MOTION_DDOT\n";
const QByteArray satTrackerLeoOrbit = "15.49315858,.00045965,51.6332,288.5889,205.0015,155.0751";
const QString satTrackerEpochFormat = QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz");

QByteArray satTrackerCsvRecord(int noradId, const QDateTime& epoch, const QByteArray& orbit,
                               const QByteArray& name = "Test satellite")
{
    return name + ",1998-067A," + epoch.toString(satTrackerEpochFormat).toLatin1()
           + ',' + orbit + ",0,U," + QByteArray::number(noradId) + ",999,1,0,0,0\n";
}

QJsonObject satTrackerAmsatRecord(int noradId, const QDateTime& epoch)
{
    return {{"AMSAT_NAME", "Test satellite"}, {"OBJECT_NAME", "Test satellite"}, {"OBJECT_ID", "1998-067A"},
            {"EPOCH", epoch.toString(satTrackerEpochFormat)}, {"MEAN_MOTION", 15.49315858},
            {"ECCENTRICITY", 0.00045965}, {"INCLINATION", 51.6332}, {"RA_OF_ASC_NODE", 288.5889},
            {"ARG_OF_PERICENTER", 205.0015}, {"MEAN_ANOMALY", 155.0751}, {"EPHEMERIS_TYPE", 0},
            {"CLASSIFICATION_TYPE", "U"}, {"NORAD_CAT_ID", noradId}, {"ELEMENT_SET_NO", 999},
            {"REV_AT_EPOCH", 1}, {"BSTAR", 0}, {"MEAN_MOTION_DOT", 0}, {"MEAN_MOTION_DDOT", 0}};
}

bool writeSatTrackerCache(const QTemporaryDir& cache, const QString& name, const QByteArray& bytes,
                          const QDateTime& modified = {})
{
    QFile file(cache.filePath(name));
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush() &&
        (!modified.isValid() || file.setFileTime(modified, QFileDevice::FileModificationTime));
}

bool sendSatTrackerStation(QUdpSocket& client, quint16 controlPort, int noradId,
                           const QJsonValue& observer = QJsonObject{{"latitude", 48.1374},
                               {"longitude", 11.5755}, {"altitudeM", 520}})
{
    const QJsonObject configuration{{"v", 1}, {"type", "configure"}, {"id", noradId},
        {"observer", observer}, {"minimumElevation", 10}};
    const auto request = QJsonDocument(configuration).toJson(QJsonDocument::Compact);
    return client.writeDatagram(request, QHostAddress::LocalHost, controlPort) == request.size();
}

QByteArray fixtureMeanAnomaly(const QDateTime& epoch, double longitude)
{
    // Position an equatorial fixture near the given meridian at its epoch.
    const QDateTime j2000(QDate(2000, 1, 1), QTime(12, 0), Qt::UTC);
    const double days = j2000.msecsTo(epoch) / 86'400'000.0;
    const double anomaly = std::fmod(std::fmod(280.46061837 + 360.98564736629 * days + longitude, 360) + 360, 360);
    return QByteArray::number(anomaly, 'f', 6);
}

QByteArray geostationaryFixtureOrbit(const QDateTime& epoch, double longitude)
{
    return "1.0027,.0001,.01,0,0," + fixtureMeanAnomaly(epoch, longitude);
}

QByteArray equatorialFixtureOrbit(const QDateTime& epoch, double longitude)
{
    return "15.0,.0001,0,0,0," + fixtureMeanAnomaly(epoch, longitude);
}

class SatTrackerTestProxy final : public QNetworkProxyFactory {
public:
    explicit SatTrackerTestProxy(quint16 port) : port_(port) {}

    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override
    {
        const auto isTrackerFeed = [](const QString& host) {
            return host == QStringLiteral("celestrak.org") || host == QStringLiteral("newark192.amsat.org");
        };
        if (isTrackerFeed(query.url().host()) || isTrackerFeed(query.peerHostName())) {
            return {QNetworkProxy(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"), port_)};
        }
        return {QNetworkProxy(QNetworkProxy::NoProxy)};
    }

private:
    const quint16 port_;
};

class Integration final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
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
    void satTrackerFilterMatches();
    void satTrackerRadioProfiles();
    void satTrackerTabs();
    void satMapLayerPersistence();
    void satMapObserverSelection();
    void satTrackerObserverSetup_data();
    void satTrackerObserverSetup();
    void satTrackerUdpControl_data();
    void satTrackerUdpControl();
    void satTrackerMapDatagrams();
    void satTrackerUpcomingDatagrams();
    void satTrackerMixedFeeds();
    void satTrackerAutomaticDownloads_data();
    void satTrackerAutomaticDownloads();
    void aboutDialog();
    void ftWorkspace();
    void ftFrequencySelection();
    void ftSendStatus();
    void ftTransmitWithoutArming();
    void ftQrzKeyChange();
    void setupDialog();
    void rigctldBandSelection();
    void rigctldStartupFrequency();
    void rigctldPtt();
    void sdrUdpFrequency();
    void liveSdrUdpPtt();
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
    QUdpSocket sdrSink_;
    QTcpServer trackerProxy_;
    QUrl openedFolder_;
};

void Integration::initTestCase()
{
    // Keep commands from tests that do not inspect SDR traffic away from the real SDR.
    QVERIFY2(bindLoopback(sdrSink_), qPrintable(sdrSink_.errorString()));
    connect(&sdrSink_, &QUdpSocket::readyRead, this, [this] {
        while (sdrSink_.hasPendingDatagrams()) sdrSink_.receiveDatagram();
    });

    // MainWindow starts the tracker even when a test only exercises its digital tab.
    QVERIFY(trackerProxy_.listen(QHostAddress::LocalHost));
    connect(&trackerProxy_, &QTcpServer::newConnection, this, [this] {
        while (auto* connection = trackerProxy_.nextPendingConnection()) {
            connection->abort();
            connection->deleteLater();
        }
    });
    QNetworkProxyFactory::setApplicationProxyFactory(new SatTrackerTestProxy(trackerProxy_.serverPort()));
}

void Integration::cleanupTestCase()
{
    QNetworkProxyFactory::setApplicationProxyFactory(nullptr);
}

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

    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* pages = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
    QVERIFY(selector && pages);
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("audioToggle")));
    auto* gain = window.findChild<QSlider*>(QStringLiteral("rxLevel"));
    QVERIFY(gain);
    QVERIFY(!gain->isEnabled());
    QCOMPARE(selector->count(), 7);
    auto* waterfallId = window.findChild<QCheckBox*>(QStringLiteral("waterfallId"));
    QVERIFY(waterfallId && waterfallId->isEnabled() && !waterfallId->isChecked());
    auto* level = window.findChild<QSlider*>(QStringLiteral("txLevel"));
    QVERIFY(level && level->isVisible());
    QVERIFY(gain->isVisible());
    QCOMPARE(selector->parentWidget(), waterfallId->parentWidget());
    const auto* controls = waterfallId->parentWidget()->parentWidget();
    const auto* levels = level->parentWidget()->parentWidget();
    QCOMPARE(gain->parentWidget()->parentWidget(), levels);
    QVERIFY(controls->isAncestorOf(levels));
    const auto txLeft = level->mapTo(controls, QPoint()).x();
    QVERIFY(txLeft >= waterfallId->mapTo(controls, QPoint()).x() + waterfallId->width());
    QVERIFY(gain->mapTo(controls, QPoint()).x() >= txLeft + level->width());
    QCOMPARE(rttyMode().waterfallIdLabel(0), QStringLiteral("RTTY"));
    QCOMPARE(sstvMode().waterfallIdLabel(int(kmsstv::Mode::martin2)), QStringLiteral("SSTV MARTIN2"));
    QCOMPARE(sstvMode().waterfallIdLabel(int(kmsstv::Mode::scottie1)), QStringLiteral("SSTV SCOTTIE1"));
    QCOMPARE(sstvMode().waterfallIdLabel(int(kmsstv::Mode::scottie2)), QStringLiteral("SSTV SCOTTIE2"));
    QCOMPARE(kgstvMode().waterfallIdLabel(int(kmkgstv::Mode::fsk4)), QStringLiteral("KG-STV 4L-FSK"));
    QCOMPARE(kgstvMode().waterfallIdLabel(int(kmhsmodem::Mode::apsk8)), QStringLiteral("KG-STV 8APSK"));
    QCOMPARE(kgstvMode().waterfallIdLabel(int(kmhsmodem::Mode::qpsk4410)), QStringLiteral("KG-STV QPSK"));
    const auto averaging = [&](bool expected, bool toggle = false) {
        auto* dialog = openSetupDialog(window);
        QVERIFY(dialog);
        auto* check = dialog->findChild<QCheckBox*>(QStringLiteral("setupAveraging"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(check && buttons && buttons->button(QDialogButtonBox::Ok));
        QCOMPARE(check->isChecked(), expected);
        if (toggle) {
            selectSetupTab(*dialog, *check);
            check->setChecked(!expected);
            buttons->button(QDialogButtonBox::Ok)->click();
        } else {
            dialog->reject();
        }
    };
    averaging(true);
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
    auto* kgstvPlot = window.findChild<QWidget*>(QStringLiteral("kgstvConstellation"));
    QVERIFY(modulation && kgstvPlot);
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
    averaging(false, true);
    averaging(true, true);
    averaging(false);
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


void Integration::satTrackerFilterMatches()
{
    constexpr int iss = 25544;
    constexpr int so50 = 27607;
    constexpr int co65 = 32785;
    constexpr int cubeBug2 = 39440;
    constexpr int qo100 = 43700;
    constexpr int inactive = 20437;
    constexpr int unavailable = 35935;
    const QJsonArray catalog{
        QJsonObject{{"id", iss}, {"name", "ISS (ZARYA)"}},
        QJsonObject{{"id", so50}, {"name", "SAUDISAT 1C"}},
        QJsonObject{{"id", so50}, {"name", "SO-50"}},
        QJsonObject{{"id", co65}, {"name", "CUTE-1.7 + APD II"}},
        QJsonObject{{"id", cubeBug2}, {"name", "CUBEBUG-2"}},
        QJsonObject{{"id", qo100}, {"name", "ES'HAIL 2"}},
        QJsonObject{{"id", inactive}, {"name", "UO-14"}},
        QJsonObject{{"id", unavailable}, {"name", "ITUpSat-1"}, {"available", false}},
    };
    const auto ids = [](const auto& matches) {
        QSet<int> result;
        for (const auto& match : matches) {
            result.insert(match.id);
        }
        return result;
    };
    const auto matching = [&](const SatelliteFilters& filters) {
        return ids(matchSatellites(catalog, filters));
    };

    SatelliteFilters filters;
    const auto unfiltered = matchSatellites(catalog, filters);
    QCOMPARE(unfiltered.size(), 5);
    QCOMPARE(ids(unfiltered), (QSet<int>{iss, so50, co65, cubeBug2, qo100}));

    filters.name = QStringLiteral("saudisat 1c");
    const auto alias = matchSatellites(catalog, filters);
    QCOMPARE(alias.size(), 1);
    QCOMPARE(alias.first().id, so50);
    QCOMPARE(alias.first().name, QStringLiteral("SO-50"));
    QVERIFY(alias.first().aliases.contains(QStringLiteral("SaudiSat-1C")));
    filters.name = QString::number(so50);
    QCOMPARE(matching(filters), QSet<int>{so50});

    filters = {};
    filters.radio = true;
    QCOMPARE(matching(filters), (QSet<int>{iss, so50, qo100}));
    filters.telemetry = true;
    QCOMPARE(matching(filters), ids(unfiltered));
    filters.radio = false;
    QCOMPARE(matching(filters), (QSet<int>{co65, cubeBug2}));
    filters.beacon = QStringLiteral("70cm");
    QCOMPARE(matching(filters), (QSet<int>{co65, cubeBug2}));

    filters = {};
    filters.mode = QStringLiteral("FM");
    filters.uplink = QStringLiteral("2m");
    filters.downlink = QStringLiteral("70cm");
    QCOMPARE(matching(filters), (QSet<int>{iss, so50}));
    filters.downlink = QStringLiteral("2m");
    QVERIFY(matching(filters).isEmpty());

    filters = {};
    filters.mode = QStringLiteral("SSB");
    filters.uplink = QStringLiteral("13cm");
    filters.downlink = QStringLiteral("3cm");
    QCOMPARE(matching(filters), QSet<int>{qo100});
}

void Integration::satTrackerRadioProfiles()
{
    const auto iss = satelliteRadioProfiles(25544);
    QVERIFY(std::any_of(iss.cbegin(), iss.cend(), [](const auto& profile) {
        return profile.mode == QStringLiteral("FM") && profile.ctcss == QStringLiteral("67.0 Hz");
    }));
    const auto qo100 = satelliteRadioProfiles(43700);
    QVERIFY(std::any_of(qo100.cbegin(), qo100.cend(), [](const auto& profile) {
        return profile.uplink.isEmpty() && profile.downlink.isEmpty()
            && profile.beacon == QStringLiteral("10489.750 MHz");
    }));
    QVERIFY(satelliteRadioProfiles(999'999'998).isEmpty());
}

void Integration::satTrackerTabs()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    const auto previousApplication = QCoreApplication::applicationName();
    const auto restoreApplication = qScopeGuard([previousApplication] {
        QCoreApplication::setApplicationName(previousApplication);
    });
    QCoreApplication::setApplicationName(QFileInfo(config.path()).fileName());
    disableAudioForLayoutTest();
    QSettings().setValue(settings::language, QStringLiteral("de"));

    const auto cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QVERIFY(!cacheRoot.isEmpty());
    QDir cache(QDir(cacheRoot).filePath(QStringLiteral("sattracker")));
    QVERIFY(!cache.exists());
    QVERIFY(QDir().mkpath(cache.path()));
    const auto removeCache = qScopeGuard([&] {
        cache.removeRecursively();
        QDir().rmdir(cacheRoot);
    });
    QFile elements(cache.filePath(QStringLiteral("celestrak.csv")));
    QVERIFY(elements.open(QIODevice::WriteOnly));
    const auto epoch = QDateTime::currentDateTimeUtc().addSecs(-60);
    const auto overStation = geostationaryFixtureOrbit(epoch, 0);
    // The equatorial fixture passes 0° longitude about 75 minutes after startup.
    constexpr double relativeRate = (15.0 - 1.002737909) * 360 / 1440;
    const auto latePass = equatorialFixtureOrbit(epoch, -76 * relativeRate);
    const auto csv = satTrackerCsvHeader + satTrackerCsvRecord(43700, epoch, overStation)
        + satTrackerCsvRecord(27607, epoch, latePass, "SO-50")
        + satTrackerCsvRecord(32785, epoch, overStation, "CO-65");
    QCOMPARE(elements.write(csv), qint64(csv.size()));
    elements.close();

    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("mainTabs"));
    auto* digital = window.findChild<QWidget*>(QStringLiteral("digitalModesPage"));
    auto* tracker = window.findChild<QWidget*>(QStringLiteral("satTrackerPage"));
    auto* map = window.findChild<QWidget*>(QStringLiteral("satMapPage"));
    QVERIFY(tabs && digital && tracker && map);
    QCOMPARE(tabs->count(), 3);
    QCOMPARE(tabs->widget(0), digital);
    QCOMPARE(tabs->widget(1), tracker);
    QCOMPARE(tabs->widget(2), map);
    QCOMPARE(tabs->currentWidget(), digital);
    auto* rxLevel = digital->findChild<QSlider*>(QStringLiteral("rxLevel"));
    auto* txLevel = digital->findChild<QSlider*>(QStringLiteral("txLevel"));
    QVERIFY(rxLevel && rxLevel->isVisible() && txLevel && txLevel->isVisible());

    auto* timestamp = tracker->findChild<QLabel*>(QStringLiteral("satSampleTime"));
    QVERIFY(timestamp);
    tabs->setCurrentWidget(tracker);
    QTRY_VERIFY(tracker->isVisible());
    QVERIFY(!digital->isVisible());
    QVERIFY(!rxLevel->isVisible() && !txLevel->isVisible());
    const auto initialTimestamp = timestamp->text();
    QTRY_VERIFY_WITH_TIMEOUT(timestamp->text() != initialTimestamp, 3500);

    tabs->setCurrentWidget(digital);
    QVERIFY(digital->isVisible());
    QVERIFY(!tracker->isVisible());
    QVERIFY(rxLevel->isVisible() && txLevel->isVisible());
    const auto previousSample = timestamp->text();
    QTRY_VERIFY_WITH_TIMEOUT(timestamp->text() != previousSample, 3500);
    tabs->setCurrentWidget(tracker);
    QVERIFY(timestamp->isVisible());

    auto* satellite = tracker->findChild<QLabel*>(QStringLiteral("satSatellite"));
    auto* filterButton = tracker->findChild<QPushButton*>(QStringLiteral("satFilterOpen"));
    auto* profiles = tracker->findChild<QTableWidget*>(QStringLiteral("satTransponderProfiles"));
    auto* mapStatus = map->findChild<QLabel*>(QStringLiteral("satMapStatus"));
    QVERIFY(satellite && filterButton && profiles && mapStatus);
    QVERIFY(!tracker->findChild<QComboBox*>(QStringLiteral("satSatellite")));
    QVERIFY(satellite->font().bold());
    QCOMPARE(filterButton->text(), QStringLiteral("Auswahl"));
    QCOMPARE(satellite->text(), QStringLiteral("ISS"));

    tabs->setCurrentWidget(map);
    QVERIFY(map->isVisible());
    QVERIFY(!rxLevel->isVisible() && !txLevel->isVisible());
    QTRY_COMPARE(map->accessibleDescription(), QStringLiteral("ISS"));
    QTRY_VERIFY(mapStatus->isVisible());

    tabs->setCurrentWidget(tracker);
    const auto useFilter = [&](int satelliteId, const SatelliteFilters& filters, bool reopen = false) {
        bool handled = false;
        QTimer respond;
        respond.setSingleShot(true);
        connect(&respond, &QTimer::timeout, &window, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            const auto closeUnexpectedDialog = qScopeGuard([dialog] {
                if (dialog->isVisible()) {
                    dialog->reject();
                }
            });
            QCOMPARE(dialog->objectName(), QStringLiteral("satFilterDialog"));
            auto* name = dialog->findChild<QLineEdit*>(QStringLiteral("satFilterName"));
            auto* radio = dialog->findChild<QCheckBox*>(QStringLiteral("satFilterRadio"));
            auto* mode = dialog->findChild<QLineEdit*>(QStringLiteral("satFilterMode"));
            auto* uplink = dialog->findChild<QComboBox*>(QStringLiteral("satFilterUplink"));
            auto* downlink = dialog->findChild<QComboBox*>(QStringLiteral("satFilterDownlink"));
            auto* results = dialog->findChild<QTableWidget*>(QStringLiteral("satFilterResults"));
            auto* choose = dialog->findChild<QPushButton*>(QStringLiteral("satFilterChoose"));
            QVERIFY(name && radio && mode && uplink && downlink && results && choose);
            if (reopen) {
                QCOMPARE(name->text(), filters.name);
                QCOMPARE(radio->isChecked(), filters.radio);
                QCOMPARE(mode->text(), filters.mode);
                QCOMPARE(uplink->currentData().toString(), filters.uplink);
                QCOMPARE(downlink->currentData().toString(), filters.downlink);
            } else {
                name->setText(filters.name);
                radio->setChecked(filters.radio);
                mode->setText(filters.mode);
                uplink->setCurrentIndex(uplink->findData(filters.uplink));
                downlink->setCurrentIndex(downlink->findData(filters.downlink));
            }
            QTRY_COMPARE(results->rowCount(), 1);
            const auto* match = results->item(0, 0);
            QVERIFY(match);
            QCOMPARE(match->data(Qt::UserRole).toInt(), satelliteId);
            if (!reopen) {
                results->selectRow(0);
                QVERIFY(choose->isEnabled());
                choose->click();
            } else {
                auto* upcoming = dialog->findChild<QPushButton*>(QStringLiteral("satFilterUpcoming"));
                QVERIFY(upcoming && upcoming->isCheckable());
                QVERIFY(!upcoming->isChecked());
                const auto onlyResult = [results](int id) {
                    if (results->rowCount() != 1) {
                        return false;
                    }
                    const auto* item = results->item(0, 0);
                    return item && item->data(Qt::UserRole).toInt() == id;
                };
                upcoming->click();
                QVERIFY(upcoming->isChecked());
                QTRY_VERIFY(onlyResult(43700));
                QCOMPARE(satellite->text(), QStringLiteral("SO-50"));

                upcoming->click();
                QVERIFY(!upcoming->isChecked());
                QTRY_VERIFY(onlyResult(satelliteId));
                QCOMPARE(name->text(), filters.name);
                QCOMPARE(radio->isChecked(), filters.radio);
                QCOMPARE(mode->text(), filters.mode);
                QCOMPARE(uplink->currentData().toString(), filters.uplink);
                QCOMPARE(downlink->currentData().toString(), filters.downlink);
            }
            handled = true;
        });
        respond.start(0);
        filterButton->click();
        return handled;
    };

    const auto hasProfile = [profiles](const QString& uplink, const QString& downlink, const QString& mode) {
        for (int row = 0; row < profiles->rowCount(); ++row) {
            const auto* tx = profiles->item(row, 1);
            const auto* rx = profiles->item(row, 2);
            const auto* modulation = profiles->item(row, 3);
            if (tx && rx && modulation && tx->text().contains(uplink) && rx->text().contains(downlink)
                && modulation->text().contains(mode)) {
                return true;
            }
        }
        return false;
    };

    SatelliteFilters filters;
    filters.name = QStringLiteral("43700");
    filters.mode = QStringLiteral("SSB");
    filters.uplink = QStringLiteral("13cm");
    filters.downlink = QStringLiteral("3cm");
    QVERIFY(useFilter(43700, filters));
    QTRY_COMPARE(satellite->text(), QStringLiteral("QO-100"));
    QTRY_VERIFY(hasProfile(QStringLiteral("2400.000"), QStringLiteral("10489.500"), QStringLiteral("SSB")));
    QVERIFY(profiles->isVisible());
    tabs->setCurrentWidget(map);
    QTRY_COMPARE(map->accessibleDescription(), QStringLiteral("QO-100"));
    QTRY_VERIFY(!mapStatus->isVisible());

    tabs->setCurrentWidget(tracker);
    filters.name = QStringLiteral("SaudiSat-1C");
    filters.radio = true;
    filters.mode = QStringLiteral("FM");
    filters.uplink = QStringLiteral("2m");
    filters.downlink = QStringLiteral("70cm");
    QVERIFY(useFilter(27607, filters));
    QTRY_COMPARE(satellite->text(), QStringLiteral("SO-50"));
    QCOMPARE(QSettings().value(QStringLiteral("satTracker/satelliteId")).toInt(), 27607);
    QTRY_VERIFY(hasProfile(QStringLiteral("145.850"), QStringLiteral("436.795"), QStringLiteral("FM")));
    QVERIFY(!hasProfile(QStringLiteral("2400.000"), QStringLiteral("10489.500"), QStringLiteral("SSB")));
    tabs->setCurrentWidget(map);
    QTRY_COMPARE(map->accessibleDescription(), QStringLiteral("SO-50"));
    QTRY_VERIFY(!mapStatus->isVisible());
    tabs->setCurrentWidget(tracker);
    QVERIFY(useFilter(27607, filters, true));
}

void Integration::satMapLayerPersistence()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("map.ini"));
    const auto layerName = QStringLiteral("satMapLayer");
    const auto vector = QStringLiteral("vector");
    const auto satellite = QStringLiteral("satellite");

    {
        QSettings preferences(path, QSettings::IniFormat);
        SatMapPage page(preferences);
        auto* layer = page.findChild<QComboBox*>(layerName);
        QVERIFY(layer);
        QCOMPARE(layer->currentData().toString(), vector);
        const auto satelliteIndex = layer->findData(satellite);
        QVERIFY(satelliteIndex >= 0);
        layer->setCurrentIndex(satelliteIndex);
        QCOMPARE(layer->currentData().toString(), satellite);
        QCOMPARE(preferences.value(settings::satMapLayer).toString(), satellite);
        preferences.sync();
    }

    {
        QSettings preferences(path, QSettings::IniFormat);
        SatMapPage page(preferences);
        auto* layer = page.findChild<QComboBox*>(layerName);
        auto* canvas = page.findChild<QWidget*>(QStringLiteral("satMapCanvas"));
        QVERIFY(layer && canvas);
        QCOMPARE(layer->currentData().toString(), satellite);
        page.resize(720, 440);
        page.show();
        QCoreApplication::processEvents();
        const QRect view(canvas->mapTo(&page, QPoint{}), canvas->size());
        QVERIFY(view.isValid());
        const auto satelliteImage = page.grab(view).toImage();

        const auto vectorIndex = layer->findData(vector);
        QVERIFY(vectorIndex >= 0);
        layer->setCurrentIndex(vectorIndex);
        QCOMPARE(layer->currentData().toString(), vector);
        const auto vectorImage = page.grab(view).toImage();
        QVERIFY(!satelliteImage.isNull() && !vectorImage.isNull());
        QCOMPARE(satelliteImage.size(), vectorImage.size());
        QVERIFY(satelliteImage != vectorImage);
        QCOMPARE(preferences.value(settings::satMapLayer).toString(), vector);
        preferences.sync();
    }

    const auto reopenedLayer = [&] {
        QSettings preferences(path, QSettings::IniFormat);
        SatMapPage page(preferences);
        const auto* layer = page.findChild<QComboBox*>(layerName);
        return layer ? layer->currentData().toString() : QString{};
    };
    QCOMPARE(reopenedLayer(), vector);
    {
        QSettings preferences(path, QSettings::IniFormat);
        preferences.setValue(settings::satMapLayer, QStringLiteral("invalid"));
        preferences.sync();
    }
    QCOMPARE(reopenedLayer(), vector);
}

void Integration::satMapObserverSelection()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    const auto previousApplication = QCoreApplication::applicationName();
    const auto restoreApplication = qScopeGuard([previousApplication] {
        QCoreApplication::setApplicationName(previousApplication);
    });
    QCoreApplication::setApplicationName(QFileInfo(directory.path()).fileName());
    disableAudioForLayoutTest();

    const auto latitudeKey = QStringLiteral("satTracker/latitude");
    const auto longitudeKey = QStringLiteral("satTracker/longitude");
    const auto altitudeKey = QStringLiteral("satTracker/altitudeM");
    QSettings preferences;
    preferences.setValue(settings::language, QStringLiteral("en"));
    preferences.setValue(latitudeKey, 23.0);
    preferences.setValue(longitudeKey, -110.0);
    preferences.setValue(altitudeKey, 654.0);
    preferences.sync();

    const auto cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QVERIFY(!cacheRoot.isEmpty());
    const auto cacheDirectory = QDir(cacheRoot).filePath(QStringLiteral("sattracker"));
    QVERIFY(!QFileInfo::exists(cacheDirectory));
    const auto removeCache = qScopeGuard([&] {
        QDir(cacheDirectory).removeRecursively();
        QDir().rmdir(cacheRoot);
    });

    MainWindow window(sdrSink_.localPort());
    window.resize(960, 740);
    window.show();
    auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("mainTabs"));
    auto* map = window.findChild<QWidget*>(QStringLiteral("satMapPage"));
    auto* tracker = window.findChild<QWidget*>(QStringLiteral("satTrackerPage"));
    QVERIFY(tabs && map && tracker);
    auto* canvas = map->findChild<QWidget*>(QStringLiteral("satMapCanvas"));
    auto* zoomIn = map->findChild<QPushButton*>(QStringLiteral("satMapZoomIn"));
    auto* reset = map->findChild<QPushButton*>(QStringLiteral("satMapReset"));
    auto* mapStatus = map->findChild<QLabel*>(QStringLiteral("satMapStatus"));
    auto* observerLabel = tracker->findChild<QLabel*>(QStringLiteral("satObserverLocation"));
    QVERIFY(canvas && zoomIn && reset && mapStatus && observerLabel);
    const auto originalLabel = observerLabel->text();
    tabs->setCurrentWidget(map);
    QTRY_VERIFY(mapStatus->isVisible());

    const auto viewRect = [canvas, map] {
        return QRectF(canvas->mapTo(map, QPoint{}), canvas->size());
    };
    const auto fit = [](const QRectF& view) {
        return std::min(view.width() / 360.0, view.height() / 180.0);
    };
    const auto nearObserver = [&](double latitude, double longitude) {
        return std::abs(preferences.value(latitudeKey).toDouble() - latitude) < 0.0001
            && std::abs(preferences.value(longitudeKey).toDouble() - longitude) < 0.0001;
    };
    const auto baseView = viewRect();
    QVERIFY(baseView.isValid());
    const double baseScale = fit(baseView);
    const auto onEarth = (baseView.center() + QPointF(35 * baseScale, 12 * baseScale)).toPoint();

    QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, onEarth);
    QTest::mouseDClick(map, Qt::RightButton, Qt::NoModifier, onEarth);
    const auto letterbox = (baseView.height() > baseView.width() / 2
        ? QPointF(baseView.center().x(), baseView.top() + 4)
        : QPointF(baseView.left() + 4, baseView.center().y())).toPoint();
    QVERIFY(baseView.contains(letterbox));
    const auto projectedPadding = (QPointF(letterbox) - baseView.center()) / baseScale;
    QVERIFY(std::abs(projectedPadding.x()) > 180 || std::abs(projectedPadding.y()) > 90);
    QTest::mouseDClick(map, Qt::LeftButton, Qt::NoModifier, letterbox);
    QCoreApplication::processEvents();
    QVERIFY(nearObserver(23.0, -110.0));

    QTest::mouseDClick(map, Qt::LeftButton, Qt::NoModifier, onEarth);
    const auto unzoomed = (QPointF(onEarth) - baseView.center()) / baseScale;
    QTRY_VERIFY(nearObserver(-unzoomed.y(), unzoomed.x()));

    zoomIn->click();
    const auto zoomView = viewRect();
    const double zoomScale = fit(zoomView) * 1.5;
    const int steps = int(std::lround(145.0 * zoomScale / 32.0));
    for (int step = 0; step < steps; ++step) {
        QTest::keyClick(map, Qt::Key_Right);
    }
    const auto overDateLine = (zoomView.center() + QPointF(55 * zoomScale, -15 * zoomScale)).toPoint();
    QVERIFY(zoomView.contains(overDateLine));
    const auto zoomed = (QPointF(overDateLine) - zoomView.center()) / zoomScale;
    const double wrappedLongitude = std::remainder(zoomed.x() + steps * 32.0 / zoomScale, 360.0);
    QVERIFY(wrappedLongitude < -140);
    const QRect markerArea(overDateLine - QPoint(5, 5), QSize(11, 11));
    const auto withoutMarker = map->grab(markerArea).toImage();
    QVERIFY(!withoutMarker.isNull());
    QTest::mouseDClick(map, Qt::LeftButton, Qt::NoModifier, overDateLine);
    QTRY_VERIFY(nearObserver(-zoomed.y(), wrappedLongitude));
    QTRY_VERIFY(map->grab(markerArea).toImage() != withoutMarker);
    QVERIFY(mapStatus->isVisible());

    reset->click();
    for (int step = 0; step < 20 && zoomIn->isEnabled(); ++step) {
        zoomIn->click();
    }
    QVERIFY(!zoomIn->isEnabled());
    const auto maxView = viewRect();
    const double maxScale = fit(maxView) * 128.0;
    const auto maxZoomClick = (maxView.center() + QPointF(100, -73)).toPoint();
    const auto selected = (QPointF(maxZoomClick) - maxView.center()) / maxScale;
    QTest::mouseDClick(map, Qt::LeftButton, Qt::NoModifier, maxZoomClick);
    QTRY_VERIFY(nearObserver(-selected.y(), selected.x()));
    QCOMPARE(preferences.value(altitudeKey).toDouble(), 654.0);

    preferences.sync();
    const QSettings reopened;
    const double latitude = reopened.value(latitudeKey).toDouble();
    const double longitude = reopened.value(longitudeKey).toDouble();
    QVERIFY(std::abs(latitude + selected.y()) < 0.0001);
    QVERIFY(std::abs(longitude - selected.x()) < 0.0001);
    QCOMPARE(reopened.value(altitudeKey).toDouble(), 654.0);
    tabs->setCurrentWidget(tracker);
    QVERIFY(observerLabel->text() != originalLabel);
    const auto locale = observerLabel->locale();
    QVERIFY(observerLabel->text().contains(locale.toString(latitude, 'f', 5)));
    QVERIFY(observerLabel->text().contains(locale.toString(longitude, 'f', 5)));

    auto* dialog = openSetupDialog(window);
    QVERIFY(dialog);
    const auto* lat = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("satLatitude"));
    const auto* lon = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("satLongitude"));
    const auto* height = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("satAltitude"));
    QVERIFY(lat && lon && height);
    QVERIFY(std::abs(lat->value() - latitude) < 0.0001);
    QVERIFY(std::abs(lon->value() - longitude) < 0.0001);
    QCOMPARE(height->value(), 654.0);
    dialog->reject();
}

void Integration::satTrackerObserverSetup_data()
{
    QTest::addColumn<bool>("savedCoordinates");
    QTest::newRow("default-station") << false;
    QTest::newRow("legacy-saved-station") << true;
}

void Integration::satTrackerObserverSetup()
{
    QFETCH(bool, savedCoordinates);
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    const auto previousApplication = QCoreApplication::applicationName();
    const auto restoreApplication = qScopeGuard([previousApplication] {
        QCoreApplication::setApplicationName(previousApplication);
    });
    QCoreApplication::setApplicationName(QFileInfo(config.path()).fileName());
    disableAudioForLayoutTest();
    QSettings configValues;
    configValues.setValue(settings::language, QStringLiteral("en"));
    configValues.setValue(QStringLiteral("satTracker/satelliteId"), 43700);
    configValues.setValue(QStringLiteral("satTracker/observerEnabled"), false);
    if (savedCoordinates) {
        configValues.setValue(QStringLiteral("satTracker/latitude"), 48.1374);
        configValues.setValue(QStringLiteral("satTracker/longitude"), 11.5755);
        configValues.setValue(QStringLiteral("satTracker/altitudeM"), 520);
    }
    configValues.sync();

    const auto cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QVERIFY(!cacheRoot.isEmpty());
    const auto cacheDirectory = QDir(cacheRoot).filePath(QStringLiteral("sattracker"));
    QVERIFY(!QFileInfo::exists(cacheDirectory));
    QVERIFY(QDir().mkpath(cacheDirectory));
    const auto removeCache = qScopeGuard([&] {
        QDir(cacheDirectory).removeRecursively();
        QDir().rmdir(cacheRoot);
    });
    QFile elements(QDir(cacheDirectory).filePath(QStringLiteral("celestrak.csv")));
    QVERIFY(elements.open(QIODevice::WriteOnly));
    const auto epoch = QDateTime::currentDateTimeUtc().addSecs(-60);
    const auto csv = satTrackerCsvHeader + satTrackerCsvRecord(43700, epoch, geostationaryFixtureOrbit(epoch, 0));
    QCOMPARE(elements.write(csv), qint64(csv.size()));
    elements.close();

    MainWindow window(sdrSink_.localPort());
    window.resize(1100, 800);
    window.show();
    auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("mainTabs"));
    auto* tracker = window.findChild<QWidget*>(QStringLiteral("satTrackerPage"));
    QVERIFY(tabs && tracker);
    tabs->setCurrentWidget(tracker);
    auto* location = tracker->findChild<QLabel*>(QStringLiteral("satObserverLocation"));
    auto* elevation = tracker->findChild<QLabel*>(QStringLiteral("satElevation"));
    QVERIFY(location && elevation);
    QVERIFY(!tracker->findChild<QCheckBox*>(QStringLiteral("satObserverEnabled")));
    QVERIFY(!tracker->findChild<QDoubleSpinBox*>(QStringLiteral("satLatitude")));
    QVERIFY(!tracker->findChild<QPushButton*>(QStringLiteral("satRefresh")));
    const auto elevationDegrees = [elevation] {
        return elevation->text().section(QChar(0x00b0), 0, 0).trimmed().toDouble();
    };

    if (savedCoordinates) {
        QTRY_VERIFY(elevationDegrees() > 25 && elevationDegrees() < 40);
    } else {
        QTRY_VERIFY(elevationDegrees() > 87);
    }

    const auto editLatitude = [&](const QString& value, QDialogButtonBox::StandardButton action) {
        auto* dialog = openSetupDialog(window);
        QVERIFY(dialog);
        auto* latitude = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("satLatitude"));
        const auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(latitude && buttons && buttons->button(action));
        selectSetupTab(*dialog, *latitude);
        latitude->setFocus();
        latitude->selectAll();
        QTest::keyClicks(latitude, value);
        QTest::keyClick(latitude, Qt::Key_Tab);
        buttons->button(action)->click();
    };

    const auto originalLocation = location->text();
    editLatitude(QStringLiteral("70"), QDialogButtonBox::Ok);
    QTRY_VERIFY(location->text() != originalLocation);
    QTRY_VERIFY(elevationDegrees() > 8 && elevationDegrees() < 14);
    QCOMPARE(configValues.value(QStringLiteral("satTracker/latitude")).toDouble(), 70.0);

    const auto appliedLocation = location->text();
    editLatitude(QStringLiteral("20"), QDialogButtonBox::Cancel);
    QCOMPARE(location->text(), appliedLocation);
    QCOMPARE(configValues.value(QStringLiteral("satTracker/latitude")).toDouble(), 70.0);
}

void Integration::satTrackerUdpControl_data()
{
    QTest::addColumn<bool>("geostationary");
    QTest::newRow("bounded-pass") << false;
    QTest::newRow("continuous-visibility") << true;
}

void Integration::satTrackerUdpControl()
{
    QFETCH(bool, geostationary);
    QTemporaryDir cache;
    QVERIFY(cache.isValid());
    const auto epoch = QDateTime::currentDateTimeUtc().addSecs(-60);
    constexpr double longitude = 11.5755;
    const auto orbit = geostationary ? geostationaryFixtureOrbit(epoch, longitude) : satTrackerLeoOrbit;
    constexpr int satelliteId = 100001;
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("celestrak.csv"),
        satTrackerCsvHeader + satTrackerCsvRecord(satelliteId, epoch, orbit)));

    QUdpSocket client;
    QVERIFY(bindLoopback(client));
    SatTracker worker(client.localPort(), cache.path());
    QVERIFY(worker.controlPort() > 0);

    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), satelliteId));

    bool catalogContainsSatellite = false;
    QJsonObject state;
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < 6000 && (!catalogContainsSatellite || state.isEmpty())) {
        if (!client.hasPendingDatagrams() && !client.waitForReadyRead(200)) {
            continue;
        }
        const auto packet = client.receiveDatagram();
        QCOMPARE(packet.senderAddress(), QHostAddress(QHostAddress::LocalHost));
        QCOMPARE(packet.senderPort(), worker.controlPort());
        const auto message = QJsonDocument::fromJson(packet.data()).object();
        QCOMPARE(message.value(QStringLiteral("v")).toInt(), 1);
        const auto type = message.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("catalog")) {
            const auto satellites = message.value(QStringLiteral("satellites")).toArray();
            catalogContainsSatellite |= std::any_of(satellites.begin(), satellites.end(), [](const auto& entry) {
                return entry.toObject().value(QStringLiteral("id")).toInt() == satelliteId;
            });
        } else if (type == QStringLiteral("state") &&
                   message.value(QStringLiteral("id")).toInt() == satelliteId &&
                   message.value(QStringLiteral("passState")).toString() != QStringLiteral("waiting") &&
                   message.value(QStringLiteral("rangeKm")).isDouble()) {
            state = message;
        }
    }

    QVERIFY(catalogContainsSatellite);
    QVERIFY(!state.isEmpty());
    QVERIFY(state.value(QStringLiteral("azimuth")).isDouble());
    QVERIFY(state.value(QStringLiteral("elevation")).isDouble());
    QVERIFY(state.value(QStringLiteral("rangeRateKmS")).isDouble());
    QVERIFY(state.value(QStringLiteral("rangeKm")).toDouble() > 0);
    QCOMPARE(state.value(QStringLiteral("status")).toString(), QStringLiteral("cached"));
    QVERIFY(QDateTime::fromString(state.value(QStringLiteral("time")).toString(), Qt::ISODate).isValid());
    QVERIFY(QDateTime::fromString(state.value(QStringLiteral("epoch")).toString(), Qt::ISODate).isValid());
    if (geostationary) {
        QCOMPARE(state.value(QStringLiteral("passState")).toString(), QStringLiteral("continuous"));
        QVERIFY(state.value(QStringLiteral("elevation")).toDouble() > 10);
        QVERIFY(state.value(QStringLiteral("active")).isNull());
        QVERIFY(state.value(QStringLiteral("next")).isNull());
    } else {
        QCOMPARE(state.value(QStringLiteral("passState")).toString(), QStringLiteral("bounded"));
        const auto next = state.value(QStringLiteral("next")).toObject();
        const auto rise = QDateTime::fromString(next.value(QStringLiteral("rise")).toString(), Qt::ISODate);
        const auto peak = QDateTime::fromString(next.value(QStringLiteral("peak")).toString(), Qt::ISODate);
        const auto set = QDateTime::fromString(next.value(QStringLiteral("set")).toString(), Qt::ISODate);
        QVERIFY(rise.isValid() && peak.isValid() && set.isValid());
        QVERIFY(rise < peak && peak < set);
        QVERIFY(next.value(QStringLiteral("peakElevation")).toDouble() > 10);
    }
}

void Integration::satTrackerMapDatagrams()
{
    QTemporaryDir cache;
    QVERIFY(cache.isValid());
    constexpr int satelliteId = 100001;
    constexpr int missingId = 100002;
    const auto epoch = QDateTime::currentDateTimeUtc().addSecs(-60);
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("celestrak.csv"),
        satTrackerCsvHeader + satTrackerCsvRecord(satelliteId, epoch, satTrackerLeoOrbit)));

    QUdpSocket client;
    QVERIFY(bindLoopback(client));
    SatTracker worker(client.localPort(), cache.path());
    QVERIFY(worker.controlPort() > 0);

    const auto receiveState = [&](int noradId, bool requireStation = false) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 3500) {
            if (!client.hasPendingDatagrams() && !client.waitForReadyRead(200)) {
                continue;
            }
            const auto packet = client.receiveDatagram();
            if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != worker.controlPort()) {
                continue;
            }
            const auto message = QJsonDocument::fromJson(packet.data()).object();
            if (message.value("v").toInt() == 1 && message.value("type").toString() == QStringLiteral("state") &&
                message.value("id").toInt() == noradId &&
                (!requireStation || message.value("rangeKm").isDouble())) {
                return message;
            }
        }
        return QJsonObject{};
    };

    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), satelliteId, QJsonValue::Null));
    const auto state = receiveState(satelliteId);
    QCOMPARE(state.value("status").toString(), QStringLiteral("no-observer"));
    const auto map = state.value("map").toObject();
    QVERIFY(!map.contains("observer"));
    QVERIFY(map.value("latitude").isDouble() && map.value("longitude").isDouble());
    const double latitude = map.value("latitude").toDouble();
    const double longitude = map.value("longitude").toDouble();
    QVERIFY(std::abs(latitude) <= 90 && std::abs(longitude) <= 180);
    const double altitudeKm = map.value("altitudeKm").toDouble();
    QVERIFY(altitudeKm > 200 && altitudeKm < 650);

    const auto past = map.value("past").toArray();
    const auto future = map.value("future").toArray();
    QCOMPARE(past.size(), 61);
    QCOMPARE(future.size(), 61);
    const QJsonArray centre{latitude, longitude};
    QCOMPARE(past.last().toArray(), centre);
    QCOMPARE(future.first().toArray(), centre);
    for (const auto& track : {past, future}) {
        for (const auto& entry : track) {
            const auto point = entry.toArray();
            QCOMPARE(point.size(), 2);
            QVERIFY(point.at(0).isDouble() && point.at(1).isDouble());
            QVERIFY(std::abs(point.at(0).toDouble()) <= 90 && std::abs(point.at(1).toDouble()) <= 180);
        }
    }

    const auto footprint = map.value("footprint").toArray();
    QCOMPARE(footprint.size(), 121);
    const double radians = std::acos(-1.0) / 180;
    constexpr double earthRadiusKm = 6371.0088;
    const double expectedCosine = earthRadiusKm / (earthRadiusKm + altitudeKm);
    for (const auto& entry : footprint) {
        const auto point = entry.toArray();
        QCOMPARE(point.size(), 2);
        QVERIFY(point.at(0).isDouble() && point.at(1).isDouble());
        const double pointLatitude = point.at(0).toDouble() * radians;
        const double deltaLongitude = (point.at(1).toDouble() - longitude) * radians;
        const double actualCosine = std::sin(latitude * radians) * std::sin(pointLatitude) +
            std::cos(latitude * radians) * std::cos(pointLatitude) * std::cos(deltaLongitude);
        QVERIFY(std::abs(expectedCosine - actualCosine) < 0.001);
    }

    const QJsonObject station{{"latitude", 48.1374}, {"longitude", 11.5755}, {"altitudeM", 520}};
    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), satelliteId, station));
    const auto stationMap = receiveState(satelliteId, true).value("map").toObject();
    const QJsonArray observer{station.value("latitude"), station.value("longitude")};
    QCOMPARE(stationMap.value("observer").toArray(), observer);

    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), missingId, station));
    const auto missing = receiveState(missingId);
    QVERIFY(!missing.isEmpty());
    QVERIFY(!missing.contains("map"));
}

void Integration::satTrackerUpcomingDatagrams()
{
    QTemporaryDir cache;
    QVERIFY(cache.isValid());
    constexpr int geoAbove = 100001;
    constexpr int geoBelow = 100002;
    constexpr int leo = 100003;
    constexpr int missing = 100004;
    const auto epoch = QDateTime::currentDateTimeUtc().addSecs(-60);
    const auto csv = satTrackerCsvHeader + satTrackerCsvRecord(geoAbove, epoch, geostationaryFixtureOrbit(epoch, 61.0))
        + satTrackerCsvRecord(geoBelow, epoch, geostationaryFixtureOrbit(epoch, 62.4))
        + satTrackerCsvRecord(leo, epoch, equatorialFixtureOrbit(epoch, 0));
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("celestrak.csv"), csv));

    QUdpSocket client;
    QVERIFY(bindLoopback(client));
    SatTracker worker(client.localPort(), cache.path());
    QVERIFY(worker.controlPort() > 0);

    const auto receive = [&](const auto& matches) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 3500) {
            if (!client.hasPendingDatagrams() && !client.waitForReadyRead(200)) {
                continue;
            }
            const auto packet = client.receiveDatagram();
            if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != worker.controlPort()) {
                continue;
            }
            const auto message = QJsonDocument::fromJson(packet.data()).object();
            if (message.value("v").toInt() == 1 && matches(message)) {
                return message;
            }
        }
        return QJsonObject{};
    };
    const auto upcoming = [&](int request, const QJsonArray& ids, const QJsonObject& observer) {
        const QJsonObject message{{"v", 1}, {"type", "upcoming"}, {"request", request},
                                  {"ids", ids}, {"observer", observer}};
        const auto bytes = QJsonDocument(message).toJson(QJsonDocument::Compact);
        if (client.writeDatagram(bytes, QHostAddress::LocalHost, worker.controlPort()) != bytes.size()) {
            return QJsonObject{};
        }
        return receive([request](const auto& reply) {
            return reply.value("type").toString() == QStringLiteral("upcoming")
                && reply.value("request").toInt() == request && reply.value("ids").isArray();
        });
    };
    const auto stateFor = [&](int id) {
        return receive([id](const auto& message) {
            return message.value("type").toString() == QStringLiteral("state") && message.value("id").toInt() == id;
        });
    };
    const QJsonObject origin{{"latitude", 0}, {"longitude", 0}, {"altitudeM", 0}};
    const auto visible = upcoming(17, QJsonArray{geoAbove, geoBelow, missing, geoAbove}, origin);
    QVERIFY(!visible.isEmpty());
    QCOMPARE(visible.value("ids").toArray(), QJsonArray{geoAbove});

    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), geoAbove, origin));
    const auto above = stateFor(geoAbove).value("elevation");
    QVERIFY(above.isDouble() && above.toDouble() > 20 && above.toDouble() < 22);
    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), geoBelow, origin));
    const auto below = stateFor(geoBelow).value("elevation");
    QVERIFY(below.isDouble() && below.toDouble() > 19 && below.toDouble() < 20);

    // At an equatorial waypoint, the satellite crosses overhead. Halfway along
    // its future track is about 24 minutes ahead, while the past waypoint will
    // only be crossed again after more than one hour.
    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), leo, QJsonValue::Null));
    const auto map = stateFor(leo).value("map").toObject();
    const auto nextTrack = map.value("future").toArray();
    const auto pastTrack = map.value("past").toArray();
    QCOMPARE(nextTrack.size(), 61);
    QCOMPARE(pastTrack.size(), 61);
    const auto nextPoint = nextTrack.at(30).toArray();
    const auto pastPoint = pastTrack.at(30).toArray();
    QCOMPARE(nextPoint.size(), 2);
    QCOMPARE(pastPoint.size(), 2);
    const auto observerAt = [](const QJsonArray& point) {
        return QJsonObject{{"latitude", point.at(0)}, {"longitude", point.at(1)}, {"altitudeM", 0}};
    };
    const auto futureObserver = observerAt(nextPoint);
    QVERIFY(sendSatTrackerStation(client, worker.controlPort(), leo, futureObserver));
    const auto current = receive([leo](const auto& message) {
        return message.value("type").toString() == QStringLiteral("state") && message.value("id").toInt() == leo
            && message.value("elevation").isDouble();
    });
    QVERIFY(!current.isEmpty());
    QVERIFY(current.value("elevation").toDouble() < 20);

    const auto future = upcoming(18, QJsonArray{leo}, futureObserver);
    QVERIFY(!future.isEmpty());
    QCOMPARE(future.value("ids").toArray(), QJsonArray{leo});

    const auto late = upcoming(19, QJsonArray{leo}, observerAt(pastPoint));
    QVERIFY(!late.isEmpty());
    QVERIFY(late.value("ids").toArray().isEmpty());
}

void Integration::satTrackerMixedFeeds()
{
    QTemporaryDir cache;
    QVERIFY(cache.isValid());
    const auto recent = QDateTime::currentDateTimeUtc().addSecs(-60);
    const auto older = recent.addSecs(-90 * 60);
    constexpr int celestrakNewer = 100101;
    constexpr int amsatNewer = 100102;
    constexpr int amsatOnly = 100103;
    constexpr int celestrakOnly = 100104;
    constexpr int incomplete = 100105;
    const auto celestrak = satTrackerCsvHeader + satTrackerCsvRecord(celestrakNewer, recent, satTrackerLeoOrbit)
        + satTrackerCsvRecord(amsatNewer, older, satTrackerLeoOrbit)
        + satTrackerCsvRecord(celestrakOnly, older, satTrackerLeoOrbit);
    const QJsonArray amsat{satTrackerAmsatRecord(celestrakNewer, older),
        satTrackerAmsatRecord(amsatNewer, recent), satTrackerAmsatRecord(amsatNewer, older),
        satTrackerAmsatRecord(amsatOnly, recent), QJsonObject{{"NORAD_CAT_ID", incomplete}}};
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("celestrak.csv"), celestrak));
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("amsat.json"),
                                 QJsonDocument(amsat).toJson(QJsonDocument::Compact)));

    QUdpSocket client;
    QVERIFY(bindLoopback(client));
    SatTracker worker(client.localPort(), cache.path());
    QVERIFY(worker.controlPort() > 0);

    const auto receive = [&](const QString& type, int noradId = 0) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 3000) {
            if (!client.hasPendingDatagrams() && !client.waitForReadyRead(200)) {
                continue;
            }
            const auto packet = client.receiveDatagram();
            if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != worker.controlPort()) {
                continue;
            }
            const auto message = QJsonDocument::fromJson(packet.data()).object();
            if (message.value("v").toInt() == 1 && message.value("type").toString() == type &&
                (noradId == 0 || (message.value("id").toInt() == noradId && message.value("rangeKm").isDouble()))) {
                return message;
            }
        }
        return QJsonObject{};
    };

    const auto catalog = receive(QStringLiteral("catalog")).value("satellites").toArray();
    const auto count = [&catalog](int noradId) {
        return std::count_if(catalog.begin(), catalog.end(), [noradId](const QJsonValue& record) {
            return record.toObject().value("id").toInt() == noradId;
        });
    };
    QCOMPARE(count(celestrakNewer), 1);
    QCOMPARE(count(amsatNewer), 1);
    QCOMPARE(count(amsatOnly), 1);
    QCOMPARE(count(celestrakOnly), 1);
    QCOMPARE(count(incomplete), 0);

    struct Selection {
        int id;
        QString source;
        QDateTime epoch;
    };
    const Selection selections[] = {
        {celestrakNewer, QStringLiteral("celestrak"), recent}, {amsatNewer, QStringLiteral("amsat"), recent},
        {amsatOnly, QStringLiteral("amsat"), recent}, {celestrakOnly, QStringLiteral("celestrak"), older},
    };
    for (const auto& selection : selections) {
        QVERIFY(sendSatTrackerStation(client, worker.controlPort(), selection.id));
        const auto state = receive(QStringLiteral("state"), selection.id);
        QVERIFY(!state.isEmpty());
        QCOMPARE(state.value("source").toString(), selection.source);
        QCOMPARE(QDateTime::fromString(state.value("epoch").toString(), Qt::ISODateWithMs), selection.epoch);
        QCOMPARE(state.value("status").toString(), QStringLiteral("cached"));
        QVERIFY(!state.value("refreshing").toBool());
    }
}

void Integration::satTrackerAutomaticDownloads_data()
{
    QTest::addColumn<int>("celestrakAgeHours");
    QTest::addColumn<int>("amsatAgeHours");
    QTest::addColumn<QByteArray>("dueHost");
    QTest::newRow("celestrak-due") << 7 << 23 << QByteArray("celestrak.org:443");
    QTest::newRow("amsat-due") << 5 << 25 << QByteArray("newark192.amsat.org:443");
}

void Integration::satTrackerAutomaticDownloads()
{
    QFETCH(int, celestrakAgeHours);
    QFETCH(int, amsatAgeHours);
    QFETCH(QByteArray, dueHost);
    QTemporaryDir cache;
    QVERIFY(cache.isValid());
    const auto now = QDateTime::currentDateTimeUtc();
    const auto epoch = now.addDays(-2);
    constexpr int satelliteId = 100001;
    constexpr int hour = 3600;
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("celestrak.csv"),
        satTrackerCsvHeader + satTrackerCsvRecord(satelliteId, epoch, satTrackerLeoOrbit),
        now.addSecs(-celestrakAgeHours * hour)));
    QVERIFY(writeSatTrackerCache(cache, QStringLiteral("amsat.json"),
        QJsonDocument(QJsonArray{satTrackerAmsatRecord(satelliteId, epoch)}).toJson(QJsonDocument::Compact),
        now.addSecs(-amsatAgeHours * hour)));

    QList<QByteArray> requests;
    QTcpServer proxy;
    QVERIFY(proxy.listen(QHostAddress::LocalHost));
    connect(&proxy, &QTcpServer::newConnection, this, [&] {
        while (auto* connection = proxy.nextPendingConnection()) {
            const auto receiveConnect = [connection, &requests] {
                if (!connection->canReadLine()) {
                    return;
                }
                const auto request = connection->readLine().trimmed().split(' ');
                if (request.value(0) == "CONNECT") {
                    requests.push_back(request.value(1));
                }
                connection->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                connection->disconnectFromHost();
            };
            connect(connection, &QTcpSocket::readyRead, connection, receiveConnect);
            connect(connection, &QTcpSocket::disconnected, connection, &QObject::deleteLater);
            receiveConnect();
        }
    });
    QNetworkProxyFactory::setApplicationProxyFactory(new SatTrackerTestProxy(proxy.serverPort()));
    const auto restoreProxy = qScopeGuard([&] {
        QNetworkProxyFactory::setApplicationProxyFactory(new SatTrackerTestProxy(trackerProxy_.serverPort()));
    });

    QUdpSocket client;
    QVERIFY(bindLoopback(client));
    SatTracker worker(client.localPort(), cache.path());
    QVERIFY(worker.controlPort() > 0);
    QTRY_VERIFY_WITH_TIMEOUT(requests.contains(dueHost), 5000);
    QCOMPARE(requests, QList<QByteArray>{dueHost});

    const bool dueCelesTrak = dueHost.startsWith("celestrak.org");
    const auto celestrakAttempt = cache.filePath(QStringLiteral("celestrak-attempt"));
    const auto amsatAttempt = cache.filePath(QStringLiteral("amsat-attempt"));
    QCOMPARE(QFileInfo::exists(celestrakAttempt), dueCelesTrak);
    QCOMPARE(QFileInfo::exists(amsatAttempt), !dueCelesTrak);
}

void Integration::aboutDialog()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    disableAudioForLayoutTest();
    QSettings().setValue(settings::language, QStringLiteral("en"));

    MainWindow window(sdrSink_.localPort());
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

    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* page = window.findChild<FtPage*>();
    QVERIFY(selector && page);
    auto* submode = page->findChild<QComboBox*>(QStringLiteral("ftSubmode"));
    auto* dial = page->findChild<QComboBox*>(QStringLiteral("ftDialFrequency"));
    auto* table = page->findChild<QTableWidget*>(QStringLiteral("ftDecodes"));
    auto* onlyCq = page->findChild<QCheckBox*>(QStringLiteral("ftOnlyCq"));
    auto* cqButton = page->findChild<QPushButton*>(QStringLiteral("ftCallCq"));
    auto* abort = page->findChild<QPushButton*>(QStringLiteral("ftAbort"));
    auto* waterfallId = window.findChild<QCheckBox*>(QStringLiteral("waterfallId"));
    auto* waterfall = window.findChild<QWidget*>(QStringLiteral("audioWaterfall"));
    QVERIFY(submode && dial && table && onlyCq && cqButton && abort && waterfallId && waterfall);
    QVERIFY(!page->findChild<QCheckBox*>(QStringLiteral("ftArmTx")));
    const int ftIndex = selector->findData(QStringLiteral("ft4-8"));
    QVERIFY(ftIndex >= 0);
    QCOMPARE(selector->itemText(ftIndex), QStringLiteral("FT4/8"));
    selector->setCurrentIndex(ftIndex);
    QTRY_VERIFY(page->isVisible());
    const auto normalSize = window.size();
    window.resize(window.minimumWidth(), normalSize.height());
    QCoreApplication::processEvents();
    for (auto* control : {dial, submode}) {
        QVERIFY(window.rect().contains(QRect(control->mapTo(&window, QPoint()), control->size())));
    }
    window.resize(normalSize);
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
    ft8::Event uploadFailed(ft8::Event::Type::QrzError);
    uploadFailed.mode = ft8::Mode::FT8;
    uploadFailed.detail = "QRZ upload fixture error";
    ft8::Event uploadSucceeded(ft8::Event::Type::QrzUploaded);
    uploadSucceeded.mode = ft8::Mode::FT4;
    uploadSucceeded.detail = "QRZ upload fixture success";
    ft8::Event invalidKey(ft8::Event::Type::QrzInvalidKey);
    invalidKey.mode = ft8::Mode::FT8;
    const auto events = FtUpdate{{uploadFailed, uploadSucceeded, invalidKey}, {}};
    const auto initialActivity = activity->toPlainText();
    page->updateFt(events);
    QCOMPARE(activity->toPlainText(), initialActivity);

    QSettings{}.setValue(settings::qrzApiKey, QStringLiteral("fixture-key"));
    page->updateFt(events);
    QVERIFY(!activity->toPlainText().contains(QStringLiteral("QRZ upload fixture error")));
    QVERIFY(activity->toPlainText().contains(QStringLiteral("QRZ upload fixture success")));
    QVERIFY(activity->toPlainText().contains(FtPage::tr("QRZ: Ungültiger Logbook-API-Schlüssel.")));
    QSettings{}.remove(settings::qrzApiKey);
    const auto screenshots = qEnvironmentVariable("KMDIGI_TEST_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        QVERIFY(window.grab().save(screenshots + QStringLiteral("/ft4-8.png")));
    }

    selector->setCurrentIndex(selector->findData(QStringLiteral("rtty")));
    QTRY_VERIFY(!page->isVisible());
    QVERIFY(waterfallId->isEnabled() && waterfallId->isVisible());
    auto* digital = window.findChild<QWidget*>(QStringLiteral("digitalModesPage"));
    QVERIFY(digital);
    QCOMPARE(waterfall->parentWidget()->parentWidget(), digital);
}

void Integration::ftFrequencySelection()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(QStringLiteral("ft.ini")), QSettings::IniFormat);
    qRegisterMetaType<FtStation>();
    FtPage page(nullptr);
    page.bindSettings(settings);
    auto* mode = page.findChild<QComboBox*>(QStringLiteral("ftSubmode"));
    auto* dial = page.findChild<QComboBox*>(QStringLiteral("ftDialFrequency"));
    QVERIFY(mode && dial);
    QCOMPARE(dial->currentData().toLongLong(), qint64(0));
    QCOMPARE(dial->itemData(1).toLongLong(), qint64(1840000));
    QCOMPARE(dial->itemData(dial->count() - 2).toLongLong(), qint64(432174000));

    QSignalSpy station(&page, &FtPage::stationChanged);
    const auto select = [dial](qint64 hz) {
        const auto index = dial->findData(hz);
        QVERIFY(index >= 0);
        dial->setCurrentIndex(index);
    };
    select(14074000);
    QVERIFY(station.size() == 1);
    QCOMPARE(station.takeFirst().at(0).value<FtStation>().dial.txHz, qint64(14074000));
    mode->setCurrentIndex(mode->findData(int(ft8::Mode::FT4)));
    QCOMPARE(dial->currentData().toLongLong(), qint64(0));
    QVERIFY(dial->findData(qint64(1840000)) < 0 && dial->findData(qint64(432174000)) < 0);
    select(7047500);
    QCOMPARE(station.last().at(0).value<FtStation>().dial.txHz, qint64(7047500));
    select(2400040000);
    const auto satellite = station.last().at(0).value<FtStation>().dial;
    QCOMPARE(satellite.txHz, qint64(2400040000));
    QCOMPARE(satellite.rxHz, qint64(10489540000));
    QCOMPARE(satellite.satellite, QStringLiteral("QO-100"));
    mode->setCurrentIndex(mode->findData(int(ft8::Mode::FT8)));
    QCOMPARE(dial->currentData().toLongLong(), qint64(14074000));
    const auto terrestrial = station.last().at(0).value<FtStation>().dial;
    QCOMPARE(terrestrial.rxHz, qint64(0));
    QVERIFY(terrestrial.satellite.isEmpty());
    mode->setCurrentIndex(mode->findData(int(ft8::Mode::FT4)));
    QCOMPARE(dial->currentData().toLongLong(), qint64(2400040000));
    page.setRadioState(true, true);
    QVERIFY(!dial->isEnabled());

    settings.sync();
    QSettings reopenedSettings(settings.fileName(), QSettings::IniFormat);
    FtPage reopened(nullptr);
    reopened.bindSettings(reopenedSettings);
    auto* reopenedDial = reopened.findChild<QComboBox*>(QStringLiteral("ftDialFrequency"));
    QVERIFY(reopenedDial);
    QCOMPARE(reopenedDial->currentData().toLongLong(), qint64(2400040000));
}

void Integration::ftSendStatus()
{
    FtPage page(nullptr);
    page.show();
    auto* label = page.findChild<QLabel*>(QStringLiteral("ftTxStatus"));
    QVERIFY(label);

    ft8::TxStatus cq;
    cq.state = ft8::State::CallingCQ;
    cq.timing = ft8::TxTiming{ft8::Time(std::chrono::hours(12)), true};
    cq.message = std::make_shared<const ft8::Message>(ft8::parse_message("CQ K1ABC FN42"));
    page.updateFt({{}, cq});
    QVERIFY(label->isVisible());
    QVERIFY(label->text().contains(QStringLiteral("Nächster TX-Slot: 12:00:00 UTC")));
    QVERIFY(label->text().contains(QStringLiteral("CQ K1ABC FN42")));
    QVERIFY(label->text().contains(QStringLiteral("Erstversuch")));

    ft8::TxStatus directed = cq;
    directed.state = ft8::State::WaitingForAcknowledgment;
    directed.peer = "W9XYZ";
    directed.message = std::make_shared<const ft8::Message>(ft8::parse_message("<W9XYZ> K1ABC R-10"));
    directed.repetition = 2;
    directed.timing->planned = false;
    page.updateFt({{}, directed});
    QVERIFY(label->text().contains(QStringLiteral("Bestätigung erwartet")));
    QVERIFY(label->text().contains(QStringLiteral("Ziel W9XYZ")));
    QVERIFY(label->text().contains(QStringLiteral("2. Wiederholung")));
    QVERIFY(label->text().contains(QStringLiteral("Frühester TX-Slot: 12:00:00 UTC")));
    QVERIFY(label->text().contains(QStringLiteral("Bei ausbleibender Antwort · <W9XYZ> K1ABC R-10")));
    QCOMPARE(label->textFormat(), Qt::PlainText);

    directed.timing.reset();
    directed.transmitting = true;
    page.updateFt({{}, directed});
    QVERIFY(label->text().startsWith(QStringLiteral("Sendet")));
    QVERIFY(!label->text().contains(QStringLiteral("TX-Slot")));
    page.updateFt({{}, ft8::TxStatus{}});
    QCOMPARE(label->text(), QStringLiteral("Empfang"));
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

void Integration::ftQrzKeyChange()
{
    AudioInterface audio(nullptr);
    FtModem modem(audio, {QStringLiteral("K1ABC"), QStringLiteral("FN42"), 1500});
    bool armed = false;
    bool started = false;
    auto automatic = ft8::AutoMode::Off;
    connect(&modem, &FtModem::updated, this, [&](const FtUpdate& update) {
        for (const auto& event : update.events) {
            if (event.type == ft8::Event::Type::StateChanged) {
                started = true;
                armed = event.armed;
                automatic = event.automatic;
            }
        }
    });
    modem.enable({0, 0, 1, int(ft8::Mode::FT8)});
    QTRY_VERIFY(started);

    ft8::Command answer(ft8::Command::Type::SetAuto);
    answer.automatic = ft8::AutoMode::AnswerCQ;
    modem.command(answer);
    QTRY_VERIFY(armed && automatic == ft8::AutoMode::AnswerCQ);
    modem.setQrzApiKey(QStringLiteral("fixture-qrz-key"));
    QTest::qWait(50);
    QCOMPARE(automatic, ft8::AutoMode::AnswerCQ);

    // Applying a change replaces libft8's receiver, which starts unarmed.
    modem.stopTransmit();
    QTRY_VERIFY(!armed && automatic == ft8::AutoMode::Off);
    modem.command(answer);
    QTRY_VERIFY(armed && automatic == ft8::AutoMode::AnswerCQ);
    modem.disable();
}

void Integration::setupDialog()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    disableAudioForLayoutTest();

    MainWindow window(sdrSink_.localPort());
    window.show();
    const auto* menu = window.findChild<QMenu*>(QStringLiteral("setupMenu"));
    QVERIFY(menu);
    QCOMPARE(menu->actions().size(), 1);
    QCOMPARE(menu->actions().constFirst()->objectName(), QStringLiteral("openSetup"));

    auto* dialog = openSetupDialog(window);
    QVERIFY(dialog);
    auto* key = dialog->findChild<QLineEdit*>(QStringLiteral("setupQrzApiKey"));
    const auto* buttons = dialog->findChild<QDialogButtonBox*>();
    QVERIFY(key && buttons);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    auto* cancel = buttons->button(QDialogButtonBox::Cancel);
    QVERIFY(ok && cancel);
    selectSetupTab(*dialog, *key);
    auto* reveal = key->findChild<QAction*>(QStringLiteral("setupRevealQrzKey"));
    auto* capture = dialog->findChild<QComboBox*>(QStringLiteral("setupCapture"));
    QVERIFY(reveal && capture && !reveal->icon().isNull());
    QCOMPARE(key->echoMode(), QLineEdit::Password);
    QVERIFY(key->isVisible());
    QVERIFY(key->text().isEmpty() && !reveal->isEnabled());

    const auto fixtureKey = QStringLiteral("fixture-qrz-key");
    key->setText(fixtureKey);
    QVERIFY(key->displayText() != fixtureKey);
    QVERIFY(reveal->isEnabled());
    reveal->trigger();
    QCOMPARE(key->displayText(), fixtureKey);
    QTRY_COMPARE_WITH_TIMEOUT(key->echoMode(), QLineEdit::Password, 6500);
    reveal->trigger();
    selectSetupTab(*dialog, *capture);
    QCOMPARE(key->echoMode(), QLineEdit::Password);
    selectSetupTab(*dialog, *key);
    reveal->trigger();
    QCOMPARE(key->displayText(), fixtureKey);
    QVERIFY(QSettings{}.value(settings::qrzApiKey).toString().isEmpty());
    ok->click();
    QVERIFY(!dialog->isVisible());
    QCOMPARE(QSettings{}.value(settings::qrzApiKey).toString(), fixtureKey);

    QCOMPARE(openSetupDialog(window), dialog);
    QCOMPARE(key->text(), fixtureKey);
    QCOMPARE(key->echoMode(), QLineEdit::Password);
    key->setText(QStringLiteral("cancelled-key"));
    cancel->click();
    QVERIFY(!dialog->isVisible());
    QCOMPARE(QSettings{}.value(settings::qrzApiKey).toString(), fixtureKey);

    QCOMPARE(openSetupDialog(window), dialog);
    QCOMPARE(key->text(), fixtureKey);
    key->clear();
    ok->click();
    QVERIFY(!QSettings{}.contains(settings::qrzApiKey));
    QCOMPARE(openSetupDialog(window), dialog);
    QVERIFY(key->text().isEmpty());

    auto* ports = dialog->findChild<QComboBox*>(QStringLiteral("setupRigDevice"));
    auto* refreshPorts = dialog->findChild<QPushButton*>(QStringLiteral("setupRigRefreshPorts"));
    QVERIFY(ports && refreshPorts && ports->isEditable());
    selectSetupTab(*dialog, *ports);
    QVERIFY(ports->currentText().isEmpty());
    const auto customPort = QStringLiteral("192.0.2.1:50001");
    ports->setEditText(customPort);
    refreshPorts->click();
    QCOMPARE(ports->currentText(), customPort);
    ok->click();
    QCOMPARE(settings::loadRig(QSettings{}).device, customPort);
    QCOMPARE(openSetupDialog(window), dialog);
    QCOMPARE(ports->currentText(), customPort);
    cancel->click();
}

void Integration::rigctldBandSelection()
{
    const auto program = QStandardPaths::findExecutable(rigctldProgram({}));
    if (program.isEmpty()) QSKIP("Install Hamlib rigctld for the CAT integration test.");

    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    disableAudioForLayoutTest();
    QSettings{}.setValue(settings::mode, QStringLiteral("ft4-8"));

    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* dialog = openSetupDialog(window);
    QVERIFY(dialog);
    auto* enabled = dialog->findChild<QCheckBox*>(QStringLiteral("setupRigEnabled"));
    auto* ptt = dialog->findChild<QCheckBox*>(QStringLiteral("setupRigPtt"));
    auto* models = dialog->findChild<QComboBox*>(QStringLiteral("setupRigModel"));
    auto* dataMode = dialog->findChild<QComboBox*>(QStringLiteral("setupRigMode"));
    auto* qo100Hz = dialog->findChild<QLineEdit*>(QStringLiteral("setupRigQo100Hz"));
    auto* buttons = dialog->findChild<QDialogButtonBox*>();
    auto* dial = window.findChild<QComboBox*>(QStringLiteral("ftDialFrequency"));
    auto* readback = window.findChild<QLabel*>(QStringLiteral("rigStatus"));
    QVERIFY(enabled && ptt && models && dataMode && qo100Hz && buttons && dial && readback);

    selectSetupTab(*dialog, *models);
    QTRY_VERIFY(models->findData(1) > 0);
    QVERIFY(models->findData(3081) > 0);
    QVERIFY(!ptt->isEnabled());
    enabled->setChecked(true);
    QVERIFY(ptt->isEnabled());
    ptt->setChecked(true);
    models->setCurrentIndex(models->findData(1));
    QVERIFY(QMetaObject::invokeMethod(models, "activated", Q_ARG(int, models->currentIndex())));
    buttons->button(QDialogButtonBox::Ok)->click();
    QVERIFY(!dialog->isVisible());
    QCOMPARE(settings::loadRig(QSettings{}).model, 1);
    QVERIFY(settings::loadRig(QSettings{}).catPtt);
    QTRY_VERIFY(readback->text().contains(QStringLiteral(" Hz")));

    const auto selectBand = [dial](qint64 hz) {
        const auto index = dial->findData(hz);
        QVERIFY(index > 0);
        dial->setCurrentIndex(index);
        QVERIFY(QMetaObject::invokeMethod(dial, "activated", Q_ARG(int, index)));
    };
    const auto shows = [readback](qint64 hz, const QString& mode) {
        return readback->text().contains(QLocale().toString(hz) + QStringLiteral(" Hz")) &&
            readback->text().endsWith(QStringLiteral(" · ") + mode);
    };
    selectBand(14074000);
    QTRY_VERIFY(shows(14074000, QStringLiteral("PKTUSB")));

    selectBand(2400040000);
    QTRY_VERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("QO-100")));
    QVERIFY(shows(14074000, QStringLiteral("PKTUSB")));

    QCOMPARE(openSetupDialog(window), dialog);
    dataMode->setCurrentIndex(dataMode->findData(false));
    qo100Hz->setText(QStringLiteral("739540000"));
    buttons->button(QDialogButtonBox::Ok)->click();
    QVERIFY(!dialog->isVisible());
    QVERIFY(!settings::loadRig(QSettings{}).dataMode);
    selectBand(2400040000);
    QTRY_VERIFY(shows(739540000, QStringLiteral("USB")));

    QCOMPARE(openSetupDialog(window), dialog);
    enabled->setChecked(false);
    buttons->button(QDialogButtonBox::Ok)->click();
    QTRY_VERIFY(!readback->isVisible());
}

void Integration::rigctldStartupFrequency()
{
    const auto program = QStandardPaths::findExecutable(rigctldProgram({}));
    if (program.isEmpty()) QSKIP("Install Hamlib rigctld for the CAT integration test.");

    QUdpSocket receiver;
    QVERIFY2(bindLoopback(receiver), qPrintable(receiver.errorString()));
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    disableAudioForLayoutTest();
    QSettings config;
    config.setValue(settings::mode, QStringLiteral("rtty"));
    config.setValue(QStringLiteral("ft4-8/mode"), int(ft8::Mode::FT4));
    config.setValue(QStringLiteral("ft4-8/ft4DialHz"), qint64(2400040000));
    config.setValue(QStringLiteral("ft4-8/ft8DialHz"), qint64(14074000));
    settings::saveRig(config, {.enabled = true, .executable = program, .model = 1,
                              .dataMode = false, .qo100Hz = 739540000});
    config.sync();

    MainWindow window(receiver.localPort());
    auto* readback = window.findChild<QLabel*>(QStringLiteral("rigStatus"));
    QVERIFY(readback);
    QTRY_VERIFY(receiver.hasPendingDatagrams());
    const auto document = QJsonDocument::fromJson(receiver.receiveDatagram().data());
    QCOMPARE(document.object(), QJsonObject({{QStringLiteral("frequency_hz"), 10489540000.0}}));
    const auto frequency = QLocale().toString(qint64(739540000)) + QStringLiteral(" Hz");
    QTRY_VERIFY(readback->text().contains(frequency) && readback->text().endsWith(QStringLiteral(" · USB")));
    QVERIFY(!receiver.hasPendingDatagrams());
}

void Integration::rigctldPtt()
{
    const auto program = QStandardPaths::findExecutable(rigctldProgram({}));
    if (program.isEmpty()) QSKIP("Install Hamlib rigctld for the CAT PTT integration test.");

    RigControl rig(nullptr);
    rig.configure({.enabled = true, .executable = program, .model = 1, .catPtt = true});
    std::optional<bool> reply;
    bool sentBeforeReply = false;
    const auto report = [&](bool ok) { reply = ok; };
    rig.setPtt(true, report, std::chrono::system_clock::now() + std::chrono::seconds(5), [&] {
        sentBeforeReply = !reply.has_value();
    });
    QTRY_VERIFY(reply.has_value());
    QVERIFY(*reply);
    QVERIFY(sentBeforeReply);
    QVERIFY(rig.pttMayBeOn());

    reply.reset();
    rig.setPtt(false, report);
    QTRY_VERIFY(reply.has_value());
    QVERIFY(*reply);
    QVERIFY(!rig.pttMayBeOn());

    reply.reset();
    rig.setPtt(true, report, std::chrono::system_clock::now() - std::chrono::seconds(1));
    QTRY_VERIFY(reply.has_value());
    QVERIFY(!*reply);
    QVERIFY(!rig.pttMayBeOn());
}

void Integration::sdrUdpFrequency()
{
    QUdpSocket receiver;
    QVERIFY2(bindLoopback(receiver), qPrintable(receiver.errorString()));
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    disableAudioForLayoutTest();
    QSettings{}.setValue(settings::mode, QStringLiteral("ft4-8"));
    QSettings{}.setValue(QStringLiteral("transceiver/sdrUdpPort"), 0);
    QSettings{}.setValue(QStringLiteral("ft4-8/ft8DialHz"), qint64(7074000));

    MainWindow window(receiver.localPort());
    window.show();
    auto* dialog = openSetupDialog(window);
    QVERIFY(dialog);
    QVERIFY(!dialog->findChild<QSpinBox*>(QStringLiteral("setupSdrUdpPort")));
    dialog->reject();
    auto* dial = window.findChild<QComboBox*>(QStringLiteral("ftDialFrequency"));
    QVERIFY(dial);

    const auto choose = [dial](qint64 hz) {
        const auto index = dial->findData(hz);
        QVERIFY(index > 0);
        dial->setCurrentIndex(index);
        QVERIFY(QMetaObject::invokeMethod(dial, "activated", Q_ARG(int, index)));
    };
    const auto checkPacket = [&](qint64 hz) {
        QTRY_VERIFY(receiver.hasPendingDatagrams());
        const auto packet = receiver.receiveDatagram();
        QCOMPARE(packet.senderAddress(), QHostAddress(QHostAddress::LocalHost));
        const auto document = QJsonDocument::fromJson(packet.data());
        QVERIFY(document.isObject());
        QCOMPARE(document.object(), QJsonObject({{QStringLiteral("frequency_hz"), double(hz)}}));
    };
    checkPacket(7074000);
    choose(144174000);
    checkPacket(144174000);
    choose(2400040000);
    checkPacket(10489540000);
}

void Integration::liveSdrUdpPtt()
{
    const auto playback = qEnvironmentVariable("KMDIGI_TEST_PLAYBACK");
    if (playback.isEmpty()) QSKIP("Set KMDIGI_TEST_PLAYBACK for the SDR UDP playback test.");

    QUdpSocket receiver;
    QVERIFY2(bindLoopback(receiver), qPrintable(receiver.errorString()));
    Radio radio(receiver.localPort());
    QSignalSpy state(&radio, &Radio::stateChanged);
    auto stop = qScopeGuard([&radio] { radio.shutdown(); });
    const auto rtty = QStringLiteral("rtty");
    radio.selectMode(rtty, false);
    radio.startAudio(disabledDeviceKey, deviceNamePrefix + playback);
    QTRY_VERIFY(!state.isEmpty() && state.last().at(3).toBool());

    const auto checkPtt = [&](bool on) {
        QTRY_VERIFY(receiver.hasPendingDatagrams());
        const auto document = QJsonDocument::fromJson(receiver.receiveDatagram().data());
        QVERIFY(document.isObject());
        QCOMPARE(document.object(), QJsonObject({{QStringLiteral("ptt"), on}}));
    };
    radio.startTransmit(rtty, {}, 0);
    checkPtt(true);
    radio.sendText(rtty, "TEST TEST");
    QTest::qWait(200);
    QVERIFY(!receiver.hasPendingDatagrams());

    radio.stopTransmit(rtty);
    checkPtt(false);

    radio.startTransmit(rtty, {}, 0);
    checkPtt(true);
    radio.shutdown();
    stop.dismiss();
    checkPtt(false);
    QVERIFY(!receiver.hasPendingDatagrams());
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
        MainWindow window(sdrSink_.localPort());
        window.show();
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* pages = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
        auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
        auto* sstvSend = window.findChild<QPushButton*>(QStringLiteral("sendButton"));
        auto* waterfallText = window.findChild<QLineEdit*>(QStringLiteral("waterfallText"));
        auto* kgstvCallsign = window.findChild<QLineEdit*>(QStringLiteral("kgstvCallsign"));
        auto* beaconText = window.findChild<QPlainTextEdit*>(QStringLiteral("pskBakeText"));
        QVERIFY(selector && pages && status && sstvSend && waterfallText && kgstvCallsign && beaconText);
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

        OverlayEditor overlay(picture, {}, &window);
        overlay.show();
        auto* ownCall = overlay.findChild<QLineEdit*>(QStringLiteral("overlayOwnCall"));
        auto* overlayApply = overlay.findChild<QPushButton*>(QStringLiteral("overlayApply"));
        QVERIFY(ownCall && overlayApply);
        ownCall->setText(QStringLiteral("DL0TEST"));
        QSignalSpy modeChanges(&window, &MainWindow::modeRequested);
        QSignalSpy audioStarts(&window, &MainWindow::audioStartRequested);

        const auto changeLanguage = [&](const QString& from, const QString& to, bool apply) {
            auto* dialog = openSetupDialog(window);
            QVERIFY(dialog);
            auto* languages = dialog->findChild<QComboBox*>(QStringLiteral("setupLanguage"));
            const auto* devices = dialog->findChild<QComboBox*>(QStringLiteral("setupCapture"));
            const auto* buttons = dialog->findChild<QDialogButtonBox*>();
            QVERIFY(languages && devices && buttons);
            const auto audioDefault = from == QStringLiteral("en") ? QStringLiteral("System default")
                                                                   : QStringLiteral("Systemstandard");
            QCOMPARE(devices->itemText(0), audioDefault);
            const auto german = languages->findData(QStringLiteral("de"));
            const auto english = languages->findData(QStringLiteral("en"));
            QVERIFY(german >= 0 && english >= 0);
            QCOMPARE(languages->count(), 2);
            QCOMPARE(languages->itemText(german), QStringLiteral("Deutsch"));
            QCOMPARE(languages->itemText(english), QStringLiteral("English"));
            QCOMPARE(languages->currentData().toString(), from);
            selectSetupTab(*dialog, *languages);
            languages->setCurrentIndex(to == QStringLiteral("en") ? english : german);
            QCOMPARE(QSettings{}.value(settings::language, QStringLiteral("de")).toString(), from);
            auto* button = buttons->button(apply ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel);
            QVERIFY(button);
            button->click();
        };
        changeLanguage(QStringLiteral("de"), QStringLiteral("en"), false);
        QCOMPARE(sstvSend->text(), QStringLiteral("Senden"));
        changeLanguage(QStringLiteral("de"), QStringLiteral("en"), true);
        QTRY_COMPARE(sstvSend->text(), QStringLiteral("Transmit"));
        QCOMPARE(selector->itemText(waterfall), QStringLiteral("Waterfall Text"));
        QCOMPARE(selector->currentIndex(), sstv);
        QCOMPARE(pages->currentWidget(), sstvPage);
        QCOMPARE(txImage->sourceFile(), imagePath);
        QVERIFY(txImage->ready());
        QCOMPARE(waterfallText->text(), QStringLiteral("CQ TEST"));
        QCOMPARE(kgstvCallsign->text(), QStringLiteral("DL0TEST"));
        QCOMPARE(kgstvCallsign->placeholderText(), QStringLiteral("Callsign"));
        QCOMPARE(beaconText->accessibleName(), QStringLiteral("Beacon text"));
        QVERIFY(status->text().contains(live ? QStringLiteral("SSTV ready")
                                             : QStringLiteral("Enable at least one audio direction")));
        QCOMPARE(sstvSend->isEnabled(), live);
        QCOMPARE(overlay.windowTitle(), QStringLiteral("Text overlay for the transmit image"));
        QCOMPARE(overlayApply->text(), QStringLiteral("Apply"));
        QCOMPARE(ownCall->text(), QStringLiteral("DL0TEST"));
        QVERIFY(modeChanges.isEmpty());
        QVERIFY(audioStarts.isEmpty());
        QCOMPARE(QSettings{}.value(settings::language).toString(), QStringLiteral("en"));

        QDialogButtonBox standardButtons(QDialogButtonBox::Cancel);
        changeLanguage(QStringLiteral("en"), QStringLiteral("de"), true);
        QTRY_COMPARE(sstvSend->text(), QStringLiteral("Senden"));
        QCOMPARE(sstvSend->isEnabled(), live);
        QCOMPARE(txImage->sourceFile(), imagePath);
        QCOMPARE(overlay.windowTitle(), QStringLiteral("Textoverlay für das Sendebild"));
        QCOMPARE(overlayApply->text(), QStringLiteral("Übernehmen"));
        QCOMPARE(ownCall->text(), QStringLiteral("DL0TEST"));
        auto cancel = standardButtons.button(QDialogButtonBox::Cancel)->text();
        QCOMPARE(cancel.remove(QLatin1Char('&')), QStringLiteral("Abbrechen"));
        QCOMPARE(translateModuleMessage("RTTY-Sendepuffer voll."), QStringLiteral("RTTY-Sendepuffer voll."));
        QCOMPARE(QSettings{}.value(settings::language).toString(), QStringLiteral("de"));

        overlay.reject();
        changeLanguage(QStringLiteral("de"), QStringLiteral("en"), true);
        QTRY_COMPARE(sstvSend->text(), QStringLiteral("Transmit"));
    }

    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* dialog = openSetupDialog(window);
    QVERIFY(dialog);
    const auto* languages = dialog->findChild<QComboBox*>(QStringLiteral("setupLanguage"));
    QVERIFY(languages);
    QCOMPARE(languages->currentData().toString(), QStringLiteral("en"));
    dialog->reject();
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
        MainWindow window(sdrSink_.localPort());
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
        MainWindow window(sdrSink_.localPort());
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
    MainWindow window(sdrSink_.localPort());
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
        MainWindow window(sdrSink_.localPort());
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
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
    MainWindow window(sdrSink_.localPort());
    auto* action = window.findChild<QAction*>(QStringLiteral("openReceivedImages"));
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* pages = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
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
        MainWindow window(sdrSink_.localPort());
        window.show();
        auto* action = window.findChild<QAction*>(QStringLiteral("editTextOverlay"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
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
        MainWindow window(sdrSink_.localPort());
        auto* action = window.findChild<QAction*>(QStringLiteral("editTextOverlay"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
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
        MainWindow window(sdrSink_.localPort());
        auto* action = window.findChild<QAction*>(QStringLiteral("editTextOverlay"));
        auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
        auto* workspace = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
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
        MainWindow window(sdrSink_.localPort());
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
    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
    QVERIFY(status);
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("libKMaudio")), 7000);
    QVERIFY(status->text().contains(live ? QString::number(kmaudio::wire::defaultPlaybackPort)
                                         : QStringLiteral("Mindestens ein Audio-Ein- oder -Ausgang muss aktiviert sein")));

    auto* dialog = openSetupDialog(window);
    QVERIFY(dialog);
    const auto* captureChoice = dialog->findChild<QComboBox*>(QStringLiteral("setupCapture"));
    const auto* playbackChoice = dialog->findChild<QComboBox*>(QStringLiteral("setupPlayback"));
    const auto* refresh = dialog->findChild<QPushButton*>(QStringLiteral("setupRefresh"));
    const auto* buttons = dialog->findChild<QDialogButtonBox*>();
    QVERIFY(captureChoice && captureChoice->isEnabled());
    QVERIFY(playbackChoice && playbackChoice->isEnabled());
    QVERIFY(refresh && refresh->isEnabled());
    QVERIFY(buttons);
    selectSetupTab(*dialog, *captureChoice);

    if (live) {
        blockedPlayback.close();
        QVERIFY(buttons->button(QDialogButtonBox::Ok));
        buttons->button(QDialogButtonBox::Ok)->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("KG-STV bereit"), 7000);
    } else {
        dialog->reject();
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

    Radio radio(sdrSink_.localPort());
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
    Radio radio(sdrSink_.localPort());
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

    MainWindow window(sdrSink_.localPort());
    window.show();
    auto* sstvSend = window.findChild<QPushButton*>(QStringLiteral("sendButton"));
    auto* kgstvSend = window.findChild<QPushButton*>(QStringLiteral("kgstvSendButton"));
    auto* waterfallId = window.findChild<QCheckBox*>(QStringLiteral("waterfallId"));
    auto* status = window.findChild<QLabel*>(QStringLiteral("radioStatus"));
    auto* selector = window.findChild<QComboBox*>(QStringLiteral("modulSelector"));
    auto* workspace = window.findChild<QStackedWidget*>(QStringLiteral("modeWorkspace"));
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

    MainWindow window(sdrSink_.localPort());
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
