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

struct FtStation {
    QString callsign;
    QString locator;
    int audioHz = 1500;
};

struct FtUpdate {
    std::vector<ft8::Event> events;
    std::optional<ft8::TxTiming> timing;
};

class FtModem final : public Modem {
    Q_OBJECT

public:
    FtModem(AudioInterface& audio, FtStation station);
    ~FtModem() override;

    void enable(ModemPorts ports) override;
    void disable() noexcept override;
    void setReceiveMode(int mode) override;
    void stopTransmit() override;
    void setStation(FtStation station);
    void command(ft8::Command command);
    void sendText(const QByteArray& text) override;

signals:
    void updated(const kmdigi::FtUpdate& update);

private:
    void startReceiver();
    bool prepareTransmit();
    void poll();
    void pollPlayback();
    void cancelPlayback();
    void report(lwkit::EventKind kind, const QByteArray& message = {});

    AudioInterface& audio_;
    FtStation station_;
    bool stationConfigured_ = false;
    std::uint64_t abortRequest_ = 0;
    std::uint32_t session_ = 0;
    ft8::Mode mode_ = ft8::Mode::FT8;
    QTimer timer_;
    std::shared_ptr<ft8::Transceiver> receiver_;
    std::optional<ft8::TxTiming> timing_;
    std::uint64_t playbackId_ = 0;
    bool started_ = false;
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
    void commandRequested(const ft8::Command& command);

private:
    void saveStation();
    void refreshControls();
    bool readyToTransmit() const;
    bool transmissionPending() const;
    bool canCallDecode(int row) const;
    void setDecodeCursor(int row);
    void refreshDecodeCursor();
    void updateClock();
    void addDecode(const ft8::Decode& decode);
    void addActivity(const QString& line);
    void filterDecodes();

    QWidget* waterfallHost_;
    QComboBox* mode_;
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
    std::optional<ft8::TxTiming> timing_;
    bool canTransmit_ = false;
    bool transmitting_ = false;
    bool busy_ = false;
};

ModeSpec ft4_8Mode();

} // namespace kmdigi

Q_DECLARE_METATYPE(kmdigi::FtStation)
Q_DECLARE_METATYPE(kmdigi::FtUpdate)
Q_DECLARE_METATYPE(ft8::Decode)
