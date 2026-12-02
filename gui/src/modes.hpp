#pragma once

#include <KMaudio/AudioProtocol.hpp>

#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <vector>

class QSettings;

namespace kmdigi {

class TxImage;

struct FrequencyMarker {
    int hz;
    QString label;
    bool showInWaterfall = true;
};

struct WaterfallProfile {
    int lowHz;
    int highHz;
    int gridHz;
    std::vector<FrequencyMarker> markers;
    int bandLowHz = 0;
    int bandHighHz = 0;
    kmaudio::SpectrumResolution resolution = kmaudio::SpectrumResolution::standard;
};

struct ModemPorts {
    quint16 receiveAudio;
    quint16 transmitAudio;
    std::uint32_t session;
    int receiveMode = 0;
};

class Modem : public QObject {
    Q_OBJECT

public:
    virtual ~Modem() = default;
    virtual void enable(ModemPorts ports) = 0;
    virtual void disable() noexcept = 0;
    virtual void setReceiveMode(int) {}
    virtual void startTransmit(const QString& file, int mode, const QString& callsign = {});
    virtual void startWaterfallText(const QString& text, int rowMs, int level);
    virtual void stopTransmit() = 0;
    virtual void sendText(const QByteArray&) {}

signals:
    void eventReceived(const QByteArray& packet);
    void payloadReceived(const QByteArray& payload);
};

class ModePage : public QWidget {
    Q_OBJECT

public:
    using QWidget::QWidget;
    virtual void bindSettings(QSettings&) {}
    virtual TxImage* transmitImage() { return nullptr; }
    virtual QWidget* spectrumSidePanel() { return nullptr; }
    virtual QWidget* waterfallHost() { return nullptr; }
    virtual void setRadioState(bool ready, bool transmitting) = 0;
    virtual void setWaterfallIdActive(bool) {}
    virtual void resetReceive() = 0;
    virtual void receive(const QByteArray& payload) = 0;

signals:
    void startRequested(const QString& file, int mode, const QString& callsign = QString());
    void waterfallTextRequested(const QString& text, int rowMs, int level);
    void stopRequested();
    void textEntered(const QByteArray& text);
    void receiveModeRequested(int mode);
    void imageReceived(const QImage& image);
};

struct ModeSpec {
    QString id;
    const char* name;
    WaterfallProfile waterfall;
    std::unique_ptr<Modem> (*makeModem)();
    ModePage* (*makePage)(QWidget*);
    QString (*waterfallIdLabel)(int) = nullptr;
    bool supportsTransmit = true;
    bool expandWaterfall = false;

    QString displayName() const;
};

const std::vector<ModeSpec>& modes();
const ModeSpec* findMode(const QString& id);
int playbackLevelAtFullScale(const QString& id, int receiveMode);

std::unique_ptr<Modem> makeRttyInterface();
std::unique_ptr<Modem> makeSstvInterface();
std::unique_ptr<Modem> makeKgstvInterface();
std::unique_ptr<Modem> makeHsmodemInterface();
bool isHsmodemMode(int mode);
std::unique_ptr<Modem> makeWaterfallTextInterface();
ModeSpec ft4_8Mode();
ModeSpec rttyMode();
ModeSpec sstvMode();
ModeSpec kgstvMode(int modulation = 0);
ModeSpec waterfallTextMode();
ModeSpec pskBakeMode();
ModeSpec mmBakeMode();

} // namespace kmdigi
