#pragma once

#include "modes.hpp"

#include <libft8/libft8.hpp>

#include <QTimer>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace lwkit { enum class EventKind : std::uint8_t; }

namespace kmdigi {

class AudioInterface;
class Radio;

struct FtDial {
    qint64 txHz = 0;
    qint64 rxHz = 0;
    QString satellite;

    bool operator==(const FtDial&) const = default;
};

struct FtStation {
    QString callsign;
    QString locator;
    int audioHz = 1500;
    FtDial dial;
};

struct FtUpdate {
    std::vector<ft8::Event> events;
    std::optional<ft8::TxStatus> status;
};

inline bool isLogbookEvent(ft8::Event::Type type)
{
    using Type = ft8::Event::Type;
    return type == Type::LogSaved || type == Type::LogError || type == Type::QrzUploaded ||
           type == Type::QrzInvalidKey || type == Type::QrzError;
}

class FtModem final : public Modem {
    Q_OBJECT

public:
    FtModem(AudioInterface& audio, FtStation station, Radio* radio = nullptr);
    ~FtModem() override;

    void enable(ModemPorts ports) override;
    void disable() noexcept override;
    void setReceiveMode(int mode) override;
    void stopTransmit() override;
    void setStation(FtStation station);
    void setQrzApiKey(const QString& key);
    void command(ft8::Command command);
    void sendText(const QByteArray& text) override;

signals:
    void updated(const kmdigi::FtUpdate& update);

private:
    void startReceiver();
    bool prepareTransmit();
    void poll();
    void pollPlayback();
    void beginPlayback(const ft8::Playback& tx, bool pttReady);
    void cancelPlayback();
    void report(lwkit::EventKind kind, const QByteArray& message = {});

    AudioInterface& audio_;
    Radio* radio_;
    FtStation station_;
    QString qrzApiKey_;
    bool qrzKeyChanged_ = false;
    bool stationConfigured_ = false;
    std::uint64_t commandSequence_ = 0;
    std::uint64_t abortRequest_ = 0;
    std::uint64_t transmitRequest_ = 0;
    std::uint32_t session_ = 0;
    ft8::Mode mode_ = ft8::Mode::FT8;
    QTimer timer_;
    std::shared_ptr<ft8::Transceiver> receiver_;
    ft8::TxStatus txStatus_;
    std::uint64_t playbackId_ = 0;
    bool started_ = false;
    bool dialLocked_ = false;
    std::optional<FtStation> pendingStation_;
};

class FtPage final : public ModePage {
    Q_OBJECT

public:
    explicit FtPage(QWidget* parent);
    void bindSettings(QSettings& settings) override;
    QWidget* waterfallHost() override { return waterfallHost_; }
    void setRadioState(bool canTransmit, bool transmitting) override;
    void resetReceive() override;
    void receive(const QByteArray&) override {}
    void updateFt(const FtUpdate& update);

signals:
    void stationChanged(const kmdigi::FtStation& station);
    void dialRequested(qint64 txHz, qint64 rxHz);
    void commandRequested(const ft8::Command& command);

private:
    void saveStation();
    QString dialSetting() const;
    void updateDialChoices(qint64 selectedHz);
    void refreshControls();
    bool readyToTransmit() const;
    bool transmissionPending() const;
    bool canCallDecode(int row) const;
    void setDecodeCursor(int row);
    void refreshDecodeCursor();
    void updateClock();
    void updateTxStatus();
    void addDecode(const ft8::Decode& decode);
    void addActivity(const QString& line);
    void filterDecodes();

    QWidget* waterfallHost_;
    QComboBox* mode_;
    QComboBox* dial_;
    QCheckBox* onlyCq_;
    QLabel* utc_;
    QLabel* nextTx_;
    QProgressBar* slot_;
    QTableWidget* decodes_;
    QPlainTextEdit* activity_;
    QLineEdit* callsign_;
    QLineEdit* locator_;
    QSpinBox* audioHz_;
    QComboBox* automatic_;
    QComboBox* parity_;
    QPushButton* cq_;
    QPushButton* abort_;
    QLineEdit* text_;
    QPushButton* send_;
    QSettings* settings_ = nullptr;
    std::optional<ft8::TxStatus> txStatus_;
    bool canTransmit_ = false;
    bool transmitting_ = false;
    bool busy_ = false;
};

ModeSpec ft4_8Mode();

} // namespace kmdigi

Q_DECLARE_METATYPE(kmdigi::FtStation)
Q_DECLARE_METATYPE(kmdigi::FtUpdate)
Q_DECLARE_METATYPE(ft8::Decode)
