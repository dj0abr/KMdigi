#include "ft4_8.hpp"
#include "language.hpp"
#include "settings.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QCursor>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace kmdigi {
namespace {

using Type = ft8::Command::Type;
using Event = ft8::Event::Type;
constexpr int maxDecodes = 400;
const auto settingsGroup = QStringLiteral("ft4-8/");
constexpr qint64 qo100TxHz = 2400040000;
constexpr qint64 qo100RxHz = 10489540000;

struct DialPreset {
    const char* band;
    qint64 ft4Hz;
    qint64 ft8Hz;
};

// WSJT-X preferred dial frequencies. Zero means no preset for that mode.
constexpr DialPreset dialPresets[]{
    {"160 m", 0, 1840000},
    {"80 m", 3575000, 3573000},
    {"60 m", 5357000, 5357000},
    {"40 m", 7047500, 7074000},
    {"30 m", 10140000, 10136000},
    {"20 m", 14080000, 14074000},
    {"17 m", 18104000, 18100000},
    {"15 m", 21140000, 21074000},
    {"12 m", 24919000, 24915000},
    {"10 m", 28180000, 28074000},
    {"6 m", 50318000, 50313000},
    {"4 m", 0, 70154000},
    {"2 m", 144170000, 144174000},
    {"1.25 m", 0, 222174000},
    {"70 cm", 0, 432174000},
};

QString utcTime(ft8::Time time)
{
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch());
    return QDateTime::fromMSecsSinceEpoch(millis.count(), Qt::UTC).toString(QStringLiteral("HH:mm:ss"));
}

QString text(const std::string& value) { return QString::fromStdString(value); }

ft8::Decode decodeAt(const QTableWidget& table, int row)
{
    return table.item(row, 4)->data(Qt::UserRole).value<ft8::Decode>();
}

} // namespace

FtPage::FtPage(QWidget* parent)
    : ModePage(parent), waterfallHost_(new QWidget), mode_(new QComboBox), dial_(new QComboBox), onlyCq_(new QCheckBox),
      utc_(new QLabel), nextTx_(new QLabel), slot_(new QProgressBar), decodes_(new QTableWidget),
      activity_(new QPlainTextEdit), callsign_(new QLineEdit), locator_(new QLineEdit),
      audioHz_(new QSpinBox),
      automatic_(new QComboBox), parity_(new QComboBox), cq_(new QPushButton), abort_(new QPushButton),
      text_(new QLineEdit), send_(new QPushButton)
{
    const auto monospace = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);

    auto* header = new QFrame;
    header->setObjectName(QStringLiteral("panel"));
    auto* headerLayout = new QFormLayout(header);
    headerLayout->setRowWrapPolicy(QFormLayout::WrapLongRows);
    headerLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    headerLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto* clockControls = new QWidget;
    auto* clockLayout = new QHBoxLayout(clockControls);
    clockLayout->setContentsMargins(0, 0, 0, 0);
    utc_->setFont(monospace);
    utc_->setObjectName(QStringLiteral("ftUtc"));
    slot_->setTextVisible(false);
    slot_->setFixedSize(114, 7);
    clockLayout->addWidget(utc_);
    clockLayout->addWidget(slot_, 0, Qt::AlignVCenter);
    auto* dialLabel = new QLabel;
    dialLabel->setBuddy(dial_);
    dial_->setObjectName(QStringLiteral("ftDialFrequency"));
    clockLayout->addWidget(dialLabel);
    clockLayout->addWidget(dial_);
    auto* modeControls = new QWidget;
    auto* modeLayout = new QHBoxLayout(modeControls);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->addStretch();
    modeLayout->addWidget(onlyCq_);
    auto* modeLabel = new QLabel;
    modeLabel->setBuddy(mode_);
    modeLayout->addWidget(modeLabel);
    mode_->setObjectName(QStringLiteral("ftSubmode"));
    mode_->addItem(QStringLiteral("FT4"), int(ft8::Mode::FT4));
    mode_->addItem(QStringLiteral("FT8"), int(ft8::Mode::FT8));
    mode_->setCurrentIndex(1);
    modeLayout->addWidget(mode_);
    headerLayout->addRow(clockControls, modeControls);
    layout->addWidget(header);

    auto* reception = new QHBoxLayout;
    reception->setSpacing(7);
    auto* messages = new QVBoxLayout;
    messages->setSpacing(4);
    decodes_->setObjectName(QStringLiteral("ftDecodes"));
    decodes_->setColumnCount(5);
    decodes_->setFont(monospace);
    decodes_->setSelectionBehavior(QAbstractItemView::SelectRows);
    decodes_->setSelectionMode(QAbstractItemView::SingleSelection);
    decodes_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    decodes_->setAlternatingRowColors(true);
    decodes_->verticalHeader()->hide();
    decodes_->verticalHeader()->setDefaultSectionSize(22);
    decodes_->horizontalHeader()->setStretchLastSection(true);
    decodes_->setColumnWidth(0, 90);
    decodes_->setColumnWidth(1, 50);
    decodes_->setColumnWidth(2, 54);
    decodes_->setColumnWidth(3, 62);
    messages->addWidget(decodes_, 1);
    auto* activityLabel = new QLabel;
    activityLabel->setBuddy(activity_);
    messages->addWidget(activityLabel);
    activity_->setObjectName(QStringLiteral("ftActivity"));
    activity_->setFont(monospace);
    activity_->setReadOnly(true);
    activity_->setMaximumBlockCount(120);
    activity_->setMaximumHeight(107);
    activity_->setLineWrapMode(QPlainTextEdit::NoWrap);
    activity_->setStyleSheet(QStringLiteral("QPlainTextEdit { color: #efbe73; }"));
    messages->addWidget(activity_);
    reception->addLayout(messages, 2);

    waterfallHost_->setObjectName(QStringLiteral("ftWaterfallHost"));
    waterfallHost_->setMinimumWidth(255);
    auto* waterfall = new QVBoxLayout(waterfallHost_);
    waterfall->setContentsMargins(0, 0, 0, 0);
    reception->addWidget(waterfallHost_, 1);
    layout->addLayout(reception, 1);

    auto* transmit = new QFrame;
    transmit->setObjectName(QStringLiteral("panel"));
    auto* controls = new QVBoxLayout(transmit);
    controls->setSpacing(7);
    auto* station = new QGridLayout;
    station->setVerticalSpacing(3);
    const auto field = [&](QWidget* input, int col) {
        auto* label = new QLabel;
        label->setBuddy(input);
        station->addWidget(label, 0, col);
        station->addWidget(input, 1, col);
        return label;
    };
    callsign_->setObjectName(QStringLiteral("ftCallsign"));
    callsign_->setMaxLength(13);
    callsign_->setFixedWidth(123);
    locator_->setObjectName(QStringLiteral("ftLocator"));
    locator_->setMaxLength(6);
    locator_->setFixedWidth(90);
    audioHz_->setRange(200, 4900);
    audioHz_->setValue(1500);
    auto* callLabel = field(callsign_, 0);
    auto* locatorLabel = field(locator_, 1);
    auto* audioLabel = field(audioHz_, 2);
    station->setColumnStretch(3, 1);
    controls->addLayout(station);

    auto* sequencing = new QHBoxLayout;
    auto* autoLabel = new QLabel;
    autoLabel->setBuddy(automatic_);
    auto* parityLabel = new QLabel;
    parityLabel->setBuddy(parity_);
    automatic_->addItem(QString{}, int(ft8::AutoMode::Off));
    automatic_->addItem(QString{}, int(ft8::AutoMode::AnswerCQ));
    automatic_->addItem(QString{}, int(ft8::AutoMode::CallCQ));
    parity_->addItem(QString{}, -1);
    parity_->addItem(QString{}, 0);
    parity_->addItem(QString{}, 1);
    cq_->setObjectName(QStringLiteral("ftCallCq"));
    abort_->setObjectName(QStringLiteral("ftAbort"));
    for (auto* control : {static_cast<QWidget*>(autoLabel), static_cast<QWidget*>(automatic_),
                          static_cast<QWidget*>(parityLabel), static_cast<QWidget*>(parity_),
                          static_cast<QWidget*>(cq_), static_cast<QWidget*>(abort_)}) {
        sequencing->addWidget(control);
    }
    sequencing->addStretch(1);
    controls->addLayout(sequencing);

    auto* freeText = new QHBoxLayout;
    auto* textLabel = new QLabel;
    textLabel->setBuddy(text_);
    text_->setObjectName(QStringLiteral("ftFreeText"));
    text_->setMaxLength(13);
    send_->setObjectName(QStringLiteral("ftSendText"));
    freeText->addWidget(textLabel);
    freeText->addWidget(text_, 1);
    freeText->addWidget(send_);
    controls->addLayout(freeText);
    nextTx_->setObjectName(QStringLiteral("ftTxStatus"));
    nextTx_->setTextFormat(Qt::PlainText);
    nextTx_->setWordWrap(true);
    nextTx_->hide();
    controls->addWidget(nextTx_);
    layout->addWidget(transmit);

    const auto changed = [this] { saveStation(); refreshControls(); };
    connect(callsign_, &QLineEdit::editingFinished, this, changed);
    connect(locator_, &QLineEdit::editingFinished, this, changed);
    connect(callsign_, &QLineEdit::textChanged, this, &FtPage::refreshControls);
    connect(locator_, &QLineEdit::textChanged, this, &FtPage::refreshControls);
    connect(audioHz_, &QSpinBox::editingFinished, this, changed);
    connect(dial_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        if (settings_) settings_->setValue(dialSetting(), dial_->currentData());
        resetReceive();
        saveStation();
    });
    const auto requestDial = [this] {
        const auto hz = dial_->currentData().toLongLong();
        if (hz > 0) emit dialRequested(hz, hz == qo100TxHz ? qo100RxHz : 0);
    };
    connect(dial_, qOverload<int>(&QComboBox::activated), this, requestDial);
    connect(mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, requestDial] {
        if (settings_) settings_->setValue(settingsGroup + QStringLiteral("mode"), mode_->currentData());
        updateDialChoices(settings_ ? settings_->value(dialSetting()).toLongLong() : 0);
        resetReceive();
        emit receiveModeRequested(mode_->currentData().toInt());
        saveStation();
        if (dial_->isEnabled()) requestDial();
    });
    onlyCq_->setObjectName(QStringLiteral("ftOnlyCq"));
    connect(onlyCq_, &QCheckBox::toggled, this, [this](bool on) {
        if (settings_) settings_->setValue(settingsGroup + QStringLiteral("onlyCq"), on);
        filterDecodes();
    });
    connect(automatic_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        ft8::Command command(Type::SetAuto);
        command.automatic = ft8::AutoMode(automatic_->currentData().toInt());
        emit commandRequested(command);
        refreshControls();
    });
    connect(cq_, &QPushButton::clicked, this, [this] {
        ft8::Command command(Type::CallCQ);
        const auto parity = parity_->currentData().toInt();
        if (parity >= 0) command.tx_parity = unsigned(parity);
        emit commandRequested(command);
    });
    connect(abort_, &QPushButton::clicked, this, [this] {
        emit commandRequested(ft8::Command(Type::Abort));
    });
    decodes_->setMouseTracking(true);
    connect(decodes_, &QTableWidget::cellEntered, this, [this](int row, int) { setDecodeCursor(row); });
    connect(decodes_, &QTableWidget::viewportEntered, this, [this] { setDecodeCursor(-1); });
    connect(decodes_->verticalScrollBar(), &QScrollBar::valueChanged, this, &FtPage::refreshDecodeCursor);
    connect(decodes_, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (!canCallDecode(row)) return;
        ft8::Command command(Type::StartQso);
        command.selected = decodeAt(*decodes_, row);
        emit commandRequested(command);
    });
    connect(text_, &QLineEdit::textChanged, this, &FtPage::refreshControls);
    connect(send_, &QPushButton::clicked, this, [this] {
        emit textEntered(text_->text().trimmed().toLatin1());
    });
    connect(text_, &QLineEdit::returnPressed, send_, &QPushButton::click);
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &FtPage::updateClock);
    timer->start(100);

    retranslateOnLanguageChange(this, [=, this] {
        onlyCq_->setText(tr("Nur CQ"));
        modeLabel->setText(tr("Betriebsart"));
        dialLabel->setText(tr("Frequenz"));
        dial_->setToolTip(tr("Frequenz am Funkgerät für den Logbucheintrag."));
        updateDialChoices(dial_->currentData().toLongLong());
        slot_->setAccessibleName(tr("UTC-Zeitschlitz"));
        decodes_->setHorizontalHeaderLabels({tr("UTC"), tr("dB"), tr("DT (s)"), tr("Hz"), tr("Nachricht")});
        decodes_->setToolTip(tr("Ein Klick auf eine anklickbare Station startet einen Anruf."));
        activityLabel->setText(tr("Eigene Nachrichten"));
        callLabel->setText(tr("Eigenes Rufzeichen"));
        locatorLabel->setText(tr("QTH-Locator"));
        audioLabel->setText(tr("TX-Audio (Hz)"));
        autoLabel->setText(tr("Auto-Modus"));
        automatic_->setItemText(0, tr("Aus"));
        automatic_->setItemText(1, tr("CQ und Direktanrufe beantworten"));
        automatic_->setItemText(2, tr("CQ wiederholen"));
        parityLabel->setText(tr("CQ-Slot"));
        parity_->setItemText(0, tr("Automatisch"));
        parity_->setItemText(1, tr("Gerade"));
        parity_->setItemText(2, tr("Ungerade"));
        cq_->setText(tr("CQ rufen"));
        abort_->setText(tr("Abbrechen"));
        textLabel->setText(tr("Freitext"));
        send_->setText(tr("Einmal senden"));
        updateClock();
        updateTxStatus();
    });
    refreshControls();
}

void FtPage::bindSettings(QSettings& settings)
{
    callsign_->setText(settings.value(settingsGroup + QStringLiteral("callsign")).toString());
    locator_->setText(settings.value(settingsGroup + QStringLiteral("locator")).toString());
    audioHz_->setValue(settings.value(settingsGroup + QStringLiteral("audioHz"), 1500).toInt());
    const int saved = mode_->findData(settings.value(settingsGroup + QStringLiteral("mode"), 8));
    const QSignalBlocker blockMode(mode_);
    mode_->setCurrentIndex(saved < 0 ? 1 : saved);
    onlyCq_->setChecked(settings.value(settingsGroup + QStringLiteral("onlyCq"), false).toBool());
    settings_ = &settings;
    updateDialChoices(settings.value(dialSetting()).toLongLong());
    saveStation();
    emit receiveModeRequested(mode_->currentData().toInt());
}

QString FtPage::dialSetting() const
{
    return settingsGroup + (mode_->currentData().toInt() == int(ft8::Mode::FT4)
        ? QStringLiteral("ft4DialHz") : QStringLiteral("ft8DialHz"));
}

void FtPage::updateDialChoices(qint64 selectedHz)
{
    const QSignalBlocker block(dial_);
    const bool ft4 = mode_->currentData().toInt() == int(ft8::Mode::FT4);
    auto locale = QLocale();
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    const auto add = [&](const QString& name, qint64 shownHz, qint64 txHz) {
        const QString mhz = locale.toString(shownHz / 1e6, 'f', shownHz % 1000 == 0 ? 3 : 4);
        dial_->addItem(QStringLiteral("%1 · %2 MHz").arg(name, mhz), txHz);
    };
    dial_->clear();
    dial_->addItem(tr("Nicht gewählt"), qint64(0));
    for (const auto& preset : dialPresets) {
        const qint64 hz = ft4 ? preset.ft4Hz : preset.ft8Hz;
        if (hz > 0) add(QString::fromLatin1(preset.band), hz, hz);
    }
    add(QStringLiteral("QO-100"), qo100RxHz, qo100TxHz);
    dial_->setCurrentIndex(qMax(0, dial_->findData(selectedHz)));
}

void FtPage::saveStation()
{
    const qint64 dialHz = dial_->currentData().toLongLong();
    const FtDial dial = dialHz == qo100TxHz
        ? FtDial{dialHz, qo100RxHz, QStringLiteral("QO-100")} : FtDial{dialHz, 0, {}};
    const FtStation station{callsign_->text().trimmed().toUpper(), locator_->text().trimmed().toUpper(),
                            audioHz_->value(), dial};
    if (settings_) {
        settings_->setValue(settingsGroup + QStringLiteral("callsign"), station.callsign);
        settings_->setValue(settingsGroup + QStringLiteral("locator"), station.locator);
        settings_->setValue(settingsGroup + QStringLiteral("audioHz"), station.audioHz);
    }
    emit stationChanged(station);
}

void FtPage::setRadioState(bool canTransmit, bool transmitting)
{
    canTransmit_ = canTransmit;
    if (transmitting_ != transmitting) {
        slot_->setStyleSheet(transmitting
            ? QStringLiteral("QProgressBar::chunk { background: #d84a4a; }")
            : QString{});
    }
    transmitting_ = transmitting;
    if (!canTransmit_) {
        busy_ = false;
        txStatus_.reset();
        updateTxStatus();
        const QSignalBlocker autoBlock(automatic_);
        automatic_->setCurrentIndex(0);
    }
    refreshControls();
}

bool FtPage::readyToTransmit() const
{
    return canTransmit_ && !callsign_->text().trimmed().isEmpty() && !locator_->text().trimmed().isEmpty();
}

bool FtPage::transmissionPending() const
{
    return busy_ || transmitting_ || (txStatus_ && txStatus_->timing);
}

bool FtPage::canCallDecode(int row) const
{
    if (!readyToTransmit() || transmissionPending() || row < 0 || !decodes_->item(row, 4) ||
        decodes_->isRowHidden(row)) return false;
    const auto message = decodeAt(*decodes_, row).message;
    return message.kind != ft8::Kind::Text && !message.source.empty() &&
           message.source != callsign_->text().trimmed().toUpper().toStdString();
}

void FtPage::setDecodeCursor(int row)
{
    if (canCallDecode(row)) decodes_->viewport()->setCursor(Qt::PointingHandCursor);
    else decodes_->viewport()->unsetCursor();
}

void FtPage::refreshDecodeCursor()
{
    setDecodeCursor(decodes_->indexAt(decodes_->viewport()->mapFromGlobal(QCursor::pos())).row());
}

void FtPage::refreshControls()
{
    const bool ready = readyToTransmit();
    const bool sending = transmissionPending();
    const bool automatic = automatic_->currentData().toInt() != int(ft8::AutoMode::Off);
    callsign_->setEnabled(!sending && !automatic);
    locator_->setEnabled(!sending && !automatic);
    audioHz_->setEnabled(!sending && !automatic);
    dial_->setEnabled(!sending && !automatic);
    automatic_->setEnabled(ready);
    parity_->setEnabled(ready && !sending);
    cq_->setEnabled(ready && !sending);
    abort_->setEnabled(canTransmit_ && (sending || automatic));
    send_->setEnabled(ready && !sending && !text_->text().trimmed().isEmpty());
    refreshDecodeCursor();
}

void FtPage::resetReceive()
{
    decodes_->setRowCount(0);
    setDecodeCursor(-1);
    activity_->clear();
    txStatus_.reset();
    updateTxStatus();
    updateClock();
}

void FtPage::updateClock()
{
    const auto now = QDateTime::currentDateTimeUtc();
    utc_->setText(now.toString(QStringLiteral("HH:mm:ss 'UTC'")));
    const auto period = mode_->currentData().toInt() == int(ft8::Mode::FT4) ? 7500 : 15000;
    slot_->setRange(0, period);
    slot_->setValue(int(now.toMSecsSinceEpoch() % period));
}

void FtPage::updateTxStatus()
{
    if (!txStatus_) {
        nextTx_->hide();
        return;
    }
    const auto& status = *txStatus_;
    const bool provisional = status.timing && !status.timing->planned;
    QString state;
    switch (status.state) {
    case ft8::State::Receiving:
        state = status.automatic == ft8::AutoMode::AnswerCQ ? tr("Warte auf CQ oder Direktanruf") : tr("Empfang");
        break;
    case ft8::State::CallingCQ:
        state = provisional ? tr("Warte auf Antwort auf CQ") : tr("CQ-Ruf");
        break;
    case ft8::State::WaitingForReport: state = tr("Rapport erwartet"); break;
    case ft8::State::WaitingForRogerReport: state = tr("R-Rapport erwartet"); break;
    case ft8::State::WaitingForAcknowledgment: state = tr("Bestätigung erwartet"); break;
    case ft8::State::Closing: state = tr("QSO-Abschluss"); break;
    case ft8::State::SendingFreeText: state = tr("Freitext"); break;
    }

    QStringList heading{status.transmitting ? tr("Sendet · %1").arg(state) : state};
    if (!status.peer.empty()) heading.append(tr("Ziel %1").arg(text(status.peer)));
    if (status.message) {
        heading.append(status.repetition ? tr("%1. Wiederholung").arg(status.repetition) : tr("Erstversuch"));
    }
    QStringList lines{heading.join(QStringLiteral(" · "))};
    if (status.timing && status.message) {
        lines.append((provisional ? tr("Frühester TX-Slot: %1 UTC") : tr("Nächster TX-Slot: %1 UTC"))
                         .arg(utcTime(status.timing->audio_start)));
    }
    if (status.message) {
        const auto message = text(status.message->text);
        lines.append(provisional ? tr("Bei ausbleibender Antwort · %1").arg(message) : message);
    }
    nextTx_->setText(lines.join(QLatin1Char('\n')));
    nextTx_->show();
}

void FtPage::addDecode(const ft8::Decode& decode)
{
    if (decodes_->rowCount() >= maxDecodes) decodes_->removeRow(0);
    const auto row = decodes_->rowCount();
    decodes_->insertRow(row);
    const QString values[] = {
        utcTime(decode.slot), QString::number(decode.snr_db), QString::number(decode.dt_seconds, 'f', 2),
        QString::number(std::lround(decode.frequency_hz)), text(decode.message.text)
    };
    for (int col = 0; col < 5; ++col) {
        auto* item = new QTableWidgetItem(values[col]);
        if (col < 4) item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        item->setForeground(decode.message.kind == ft8::Kind::CQ ? QColor(104, 221, 231) : QColor(218, 231, 244));
        decodes_->setItem(row, col, item);
    }
    decodes_->item(row, 4)->setData(Qt::UserRole, QVariant::fromValue(decode));
    const bool hidden = onlyCq_->isChecked() && decode.message.kind != ft8::Kind::CQ;
    decodes_->setRowHidden(row, hidden);
    if (!hidden) decodes_->scrollToBottom();

    const auto own = callsign_->text().trimmed().toUpper().toStdString();
    if (!own.empty() && (decode.message.destination == own || decode.message.source == own)) {
        addActivity(QStringLiteral("%1 RX  %2 Hz  %3").arg(values[0], values[3], values[4]));
    }
}

void FtPage::addActivity(const QString& line)
{
    activity_->appendPlainText(line);
    auto* scrollbar = activity_->verticalScrollBar();
    scrollbar->setValue(scrollbar->maximum());
}

void FtPage::filterDecodes()
{
    for (int row = 0; row < decodes_->rowCount(); ++row) {
        decodes_->setRowHidden(row, onlyCq_->isChecked() &&
                                    decodeAt(*decodes_, row).message.kind != ft8::Kind::CQ);
    }
    decodes_->scrollToBottom();
    refreshDecodeCursor();
}

void FtPage::updateFt(const FtUpdate& update)
{
    const auto mode = ft8::Mode(mode_->currentData().toInt());
    const QSignalBlocker autoBlock(automatic_);
    for (const auto& event : update.events) {
        // The logbook worker can finish after the user switches between FT4 and FT8.
        if (isLogbookEvent(event.type)) {
            if (event.type == Event::QrzError) continue;
            const bool qrzNotice = event.type == Event::QrzUploaded || event.type == Event::QrzInvalidKey;
            if (qrzNotice && (!settings_ || settings_->value(settings::qrzApiKey).toString().trimmed().isEmpty())) {
                continue;
            }
            const auto detail = event.type == Event::QrzInvalidKey
                ? tr("QRZ: Ungültiger Logbook-API-Schlüssel.") : text(event.detail);
            if (!detail.isEmpty()) {
                addActivity(event.utc == ft8::Time{} ? detail
                    : QStringLiteral("%1  %2").arg(utcTime(event.utc), detail));
            }
            continue;
        }
        if (event.mode != mode) continue;
        busy_ = event.state != ft8::State::Receiving;
        automatic_->setCurrentIndex(automatic_->findData(int(event.automatic)));
        if (event.rx) addDecode(*event.rx);
        if (event.tx) {
            addActivity(QStringLiteral("%1 TX  %2 Hz  %3")
                        .arg(utcTime(event.utc), QString::number(std::lround(event.frequency_hz)),
                             text(event.tx->text)));
        }
        if ((event.type == Event::CommandRejected || event.type == Event::SlotMissed ||
             event.type == Event::Radio) && !event.detail.empty()) {
            addActivity(QStringLiteral("%1  %2").arg(utcTime(event.utc), text(event.detail)));
        }
    }
    if (update.status && update.status->mode == mode) {
        txStatus_ = update.status;
        busy_ = txStatus_->state != ft8::State::Receiving;
        automatic_->setCurrentIndex(automatic_->findData(int(txStatus_->automatic)));
    }
    updateTxStatus();
    refreshControls();
}

ModeSpec ft4_8Mode()
{
    return {QStringLiteral("ft4-8"), QT_TRANSLATE_NOOP("Modes", "FT4/8"),
            {0, 5000, 1000, {}, 200, 4000, kmaudio::SpectrumResolution::narrowband},
            nullptr, [](QWidget* parent) -> ModePage* { return new FtPage(parent); }};
}

} // namespace kmdigi
