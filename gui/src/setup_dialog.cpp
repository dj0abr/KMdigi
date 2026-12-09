#include "setup_dialog.hpp"
#include "audio_interface.hpp"
#include "language.hpp"
#include "rig_setup.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace kmdigi {
namespace {

QLabel* fieldLabel(QWidget* input)
{
    auto* label = new QLabel;
    label->setBuddy(input);
    return label;
}

QDoubleSpinBox* coordinate(const char* name, double minimum, double maximum, int decimals, const QString& suffix)
{
    auto* input = new QDoubleSpinBox;
    input->setObjectName(QString::fromLatin1(name));
    input->setDecimals(decimals);
    input->setRange(minimum, maximum);
    input->setSuffix(suffix);
    input->setKeyboardTracking(false);
    return input;
}

QIcon eyeIcon(const QColor& color, bool crossed)
{
    QPixmap icon(32, 32);
    icon.setDevicePixelRatio(2);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath outline(QPointF(1.5, 8));
    outline.cubicTo(5, 2, 11, 2, 14.5, 8);
    outline.cubicTo(11, 14, 5, 14, 1.5, 8);
    painter.drawPath(outline);
    painter.drawEllipse(QPointF(8, 8), 2.25, 2.25);
    if (crossed) painter.drawLine(QPointF(2, 2), QPointF(14, 14));
    painter.end();
    return QIcon(icon);
}

void populateDevices(QComboBox& box, const QStringList& devices, const QString& selection)
{
    const QSignalBlocker block(box);
    box.clear();
    box.addItem(SetupDialog::tr("Systemstandard"), defaultDeviceKey);
    box.addItem(SetupDialog::tr("Deaktiviert"), disabledDeviceKey);
    for (const auto& name : devices) {
        if (devices.count(name) == 1) {
            box.addItem(name, deviceNamePrefix + name);
        }
    }

    const auto key = selection.isEmpty() ? defaultDeviceKey : selection;
    auto index = box.findData(key);
    if (index < 0) {
        const auto name = key.startsWith(deviceNamePrefix) ? key.mid(deviceNamePrefix.size()) : key;
        box.addItem(SetupDialog::tr("%1 · nicht eindeutig verfügbar").arg(name), key);
        index = box.count() - 1;
    }
    box.setCurrentIndex(index);
}

} // namespace

SetupDialog::SetupDialog(QWidget* parent)
    : QDialog(parent), tabs_(new QTabWidget), capture_(new QComboBox), playback_(new QComboBox),
      refresh_(new QPushButton), latitude_{coordinate("satLatitude", -90.0, 90.0, 5, QStringLiteral("°"))},
      longitude_{coordinate("satLongitude", -180.0, 180.0, 5, QStringLiteral("°"))},
      altitude_{coordinate("satAltitude", -500.0, 10000.0, 0, QStringLiteral(" m"))},
      language_(new QComboBox), averaging_(new QCheckBox), qrzApiKey_(new QLineEdit), rig_(new RigSetup)
{
    setObjectName(QStringLiteral("setupDialog"));
    resize(530, 250);
    tabs_->setObjectName(QStringLiteral("setupTabs"));
    capture_->setObjectName(QStringLiteral("setupCapture"));
    playback_->setObjectName(QStringLiteral("setupPlayback"));
    refresh_->setObjectName(QStringLiteral("setupRefresh"));
    language_->setObjectName(QStringLiteral("setupLanguage"));
    averaging_->setObjectName(QStringLiteral("setupAveraging"));
    qrzApiKey_->setObjectName(QStringLiteral("setupQrzApiKey"));
    qrzApiKey_->setEchoMode(QLineEdit::Password);
    constexpr auto keyHints = Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase;
    qrzApiKey_->setInputMethodHints(keyHints | Qt::ImhHiddenText);
    const auto eyeColor = qrzApiKey_->palette().color(QPalette::Text);
    const auto showEye = eyeIcon(eyeColor, false);
    const auto hideEye = eyeIcon(eyeColor, true);
    auto* revealKey = qrzApiKey_->addAction(showEye, QLineEdit::TrailingPosition);
    revealKey->setObjectName(QStringLiteral("setupRevealQrzKey"));
    revealKey->setCheckable(true);
    revealKey->setEnabled(false);
    auto* hideKeyTimer = new QTimer(this);
    hideKeyTimer->setSingleShot(true);
    hideKeyTimer->setInterval(5000);
    const auto maskKey = [revealKey] { revealKey->setChecked(false); };
    const auto updateKeyAction = [revealKey] {
        revealKey->setText(revealKey->isChecked() ? tr("API-Schlüssel verdecken") : tr("API-Schlüssel einblenden"));
    };
    connect(revealKey, &QAction::toggled, this, [=, this](bool visible) {
        qrzApiKey_->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
        qrzApiKey_->setInputMethodHints(visible ? keyHints : keyHints | Qt::ImhHiddenText);
        revealKey->setIcon(visible ? hideEye : showEye);
        updateKeyAction();
        if (visible) hideKeyTimer->start();
        else hideKeyTimer->stop();
    });
    connect(qrzApiKey_, &QLineEdit::textChanged, this, [revealKey, maskKey](const QString& text) {
        if (text.isEmpty()) maskKey();
        revealKey->setEnabled(!text.isEmpty());
    });
    connect(hideKeyTimer, &QTimer::timeout, this, maskKey);
    connect(this, &QDialog::finished, this, maskKey);
    for (auto* box : {capture_, playback_}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
    }
    language_->addItem(QStringLiteral("Deutsch"), QStringLiteral("de"));
    language_->addItem(QStringLiteral("English"), QStringLiteral("en"));

    auto* audioPage = new QWidget;
    auto* audioLayout = new QVBoxLayout(audioPage);
    auto* devices = new QFormLayout;
    devices->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto* captureLabel = fieldLabel(capture_);
    auto* playbackLabel = fieldLabel(playback_);
    devices->addRow(captureLabel, capture_);
    devices->addRow(playbackLabel, playback_);
    audioLayout->addLayout(devices);
    audioLayout->addWidget(refresh_, 0, Qt::AlignLeft);
    audioLayout->addStretch();
    const int audioTab = tabs_->addTab(audioPage, QString());

    auto* observer = new QWidget;
    auto* observerLayout = new QFormLayout(observer);
    auto* latitudeLabel = fieldLabel(latitude_.input);
    auto* longitudeLabel = fieldLabel(longitude_.input);
    auto* altitudeLabel = fieldLabel(altitude_.input);
    observerLayout->addRow(latitudeLabel, latitude_.input);
    observerLayout->addRow(longitudeLabel, longitude_.input);
    observerLayout->addRow(altitudeLabel, altitude_.input);
    const int observerTab = tabs_->addTab(observer, QString());

    auto* appearance = new QWidget;
    auto* appearanceLayout = new QFormLayout(appearance);
    auto* languageLabel = fieldLabel(language_);
    appearanceLayout->addRow(languageLabel, language_);
    appearanceLayout->addRow(averaging_);
    const int appearanceTab = tabs_->addTab(appearance, QString());

    auto* logbook = new QWidget;
    auto* logbookLayout = new QFormLayout(logbook);
    logbookLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto* qrzLabel = fieldLabel(qrzApiKey_);
    logbookLayout->addRow(qrzLabel, qrzApiKey_);
    const int logbookTab = tabs_->addTab(logbook, QString());
    const int rigTab = tabs_->addTab(rig_, QString());
    connect(tabs_, &QTabWidget::currentChanged, this, [this, rigTab, logbookTab, maskKey](int index) {
        if (index != logbookTab) maskKey();
        if (index == rigTab) rig_->loadModels();
    });

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (rig_->canApply()) accept();
        else tabs_->setCurrentWidget(rig_);
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    retranslateOnLanguageChange(this, [=, this] {
        setLocale(QLocale());
        setWindowTitle(tr("Einstellungen"));
        tabs_->setTabText(audioTab, tr("Audio"));
        tabs_->setTabText(observerTab, tr("Beobachterstandort"));
        tabs_->setTabText(appearanceTab, tr("Oberfläche"));
        tabs_->setTabText(logbookTab, tr("Logbuch"));
        tabs_->setTabText(rigTab, tr("Transceiver"));
        captureLabel->setText(tr("Aufnahme"));
        playbackLabel->setText(tr("Wiedergabe"));
        refresh_->setText(tr("Geräte aktualisieren"));
        latitudeLabel->setText(tr("Breite"));
        longitudeLabel->setText(tr("Länge"));
        altitudeLabel->setText(tr("Höhe"));
        languageLabel->setText(tr("Sprache"));
        averaging_->setText(tr("FFT-Mittelung der gewählten Betriebsart"));
        qrzLabel->setText(tr("QRZ.com-API-Schlüssel"));
        updateKeyAction();
        updateDevices();
    });
}

void SetupDialog::showChoices(const SetupValues& values, bool canChangeAudio, bool canRefreshAudio)
{
    populateDevices(*capture_, captureNames_, values.captureKey);
    populateDevices(*playback_, playbackNames_, values.playbackKey);
    latitude_.load(values.latitude);
    longitude_.load(values.longitude);
    altitude_.load(values.altitudeM);
    const int language = language_->findData(values.language);
    language_->setCurrentIndex(language < 0 ? 0 : language);
    averaging_->setChecked(values.spectrumAveraging);
    qrzApiKey_->setText(values.qrzApiKey);
    rig_->load(values.rig);
    if (tabs_->currentWidget() == rig_) rig_->loadModels();
    setAudioAvailability(canChangeAudio, canRefreshAudio);
    open();
}

void SetupDialog::setAudioAvailability(bool canChangeAudio, bool canRefreshAudio)
{
    capture_->setEnabled(canChangeAudio);
    playback_->setEnabled(canChangeAudio);
    refresh_->setEnabled(canChangeAudio && canRefreshAudio);
}

void SetupDialog::setDevices(const QStringList& capture, const QStringList& playback)
{
    captureNames_ = capture;
    playbackNames_ = playback;
    updateDevices();
}

QPushButton* SetupDialog::refreshButton() const
{
    return refresh_;
}

SetupValues SetupDialog::values() const
{
    return {capture_->currentData().toString(), playback_->currentData().toString(),
            language_->currentData().toString(), qrzApiKey_->text().trimmed(), latitude_.value(), longitude_.value(),
            altitude_.value(), averaging_->isChecked(), rig_->values()};
}

bool SetupDialog::audioPageSelected() const
{
    return tabs_->currentIndex() == 0;
}

void SetupDialog::updateDevices()
{
    populateDevices(*capture_, captureNames_, capture_->currentData().toString());
    populateDevices(*playback_, playbackNames_, playback_->currentData().toString());
}

void SetupDialog::Coordinate::load(double value)
{
    original = std::isfinite(value) ? std::clamp(value, input->minimum(), input->maximum()) : 0.0;
    input->setValue(original);
    displayed = input->value();
}

double SetupDialog::Coordinate::value() const
{
    const double current = input->value();
    // Saving another tab must not round an unchanged position picked from the map.
    return current == displayed ? original : current;
}

} // namespace kmdigi
