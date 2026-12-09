#include "sat_tracker_page.hpp"
#include "language.hpp"
#include "sat_filter_dialog.hpp"
#include "satellite_filters.hpp"

#include <sattracker/tracker.hpp>

#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLocale>
#include <QNetworkDatagram>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace kmdigi {
namespace {

const auto latitudeSetting = QStringLiteral("satTracker/latitude");
const auto longitudeSetting = QStringLiteral("satTracker/longitude");
const auto altitudeSetting = QStringLiteral("satTracker/altitudeM");
const auto minimumElevationSetting = QStringLiteral("satTracker/minimumElevation");
const auto satelliteSetting = QStringLiteral("satTracker/satelliteId");
const auto missing = QStringLiteral("–");
constexpr int defaultSatelliteId = 25544;
constexpr int maxDatagramBytes = 32 * 1024;

const auto trackerStyle = QStringLiteral(R"(
    QWidget#satTrackerContent { background-color: #13202d; }
    QGroupBox {
        background-color: #1b2b3a;
        border: 1px solid #354d60;
        border-radius: 8px;
        margin-top: 0.8em;
        padding: 3px;
    }
    QGroupBox::title {
        subcontrol-origin: margin;
        left: 10px;
        padding: 0 5px;
        background-color: #13202d;
        color: #bad1e3;
    }
    QGroupBox#satSelection { background-color: #173441; border-color: #416a76; }
    QGroupBox#satSelection::title { color: #a4e5e9; }
    QGroupBox#satPosition { background-color: #192e3e; border-color: #36586e; }
    QGroupBox#satPosition::title { color: #a0d4f0; }
    QGroupBox#satPasses { background-color: #272d41; border-color: #514d69; }
    QGroupBox#satPasses::title { color: #d3c8ee; }
    QGroupBox#satTransponders { background-color: #1a3037; border-color: #3d5d62; }
    QGroupBox#satTransponders::title { color: #a3ddcf; }
    QLabel { color: #e3edf5; }
    QLabel#satSatellite { color: #b6f0eb; }
    QLabel#satDataStatus, QLabel#satElementsAge, QLabel#satSampleTime, QLabel#satTransponderEmpty {
        color: #b1cad9;
    }
    QLabel#satAzimuth, QLabel#satElevation, QLabel#satRange, QLabel#satRangeRate { color: #abdfff; }
    QLabel#satActivePass, QLabel#satNextPass { color: #f0d7a9; }
    QPushButton#satFilterOpen {
        background-color: #255763;
        border-color: #528e99;
        color: #e6fffa;
    }
    QPushButton#satFilterOpen:hover { background-color: #2e6976; }
    QPushButton#satFilterOpen:pressed { background-color: #204953; }
    QPushButton#satFilterOpen:focus { border-color: #a1e2df; }
    QTableWidget#satTransponderProfiles {
        background-color: #172a33;
        alternate-background-color: #213940;
        border: 1px solid #38575e;
        color: #e3edf5;
        selection-background-color: #356271;
        selection-color: #f3fcff;
    }
    QTableWidget#satTransponderProfiles QHeaderView::section {
        background-color: #2a4951;
        border: none;
        border-right: 1px solid #3e6068;
        color: #d0eee6;
        padding: 3px 4px;
    }
)");

double loadCoordinate(const QSettings& settings, const QString& key, double minimum, double maximum)
{
    const double value = settings.value(key, 0).toDouble();
    return std::isfinite(value) ? std::clamp(value, minimum, maximum) : 0.0;
}

QDoubleSpinBox* coordinate(const char* name, double minimum, double maximum, int decimals, double value,
                           const QString& suffix)
{
    auto* box = new QDoubleSpinBox;
    box->setObjectName(QString::fromLatin1(name));
    box->setDecimals(decimals);
    box->setRange(minimum, maximum);
    box->setSuffix(suffix);
    box->setKeyboardTracking(false);
    box->setValue(value);
    return box;
}

QLabel* reading(const char* name)
{
    auto* label = new QLabel;
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QString sourceName(const QString& source)
{
    if (source == QStringLiteral("celestrak")) {
        return QStringLiteral("CelesTrak");
    }
    if (source == QStringLiteral("amsat")) {
        return QStringLiteral("AMSAT");
    }
    return {};
}

QDateTime fromWireTime(const QJsonValue& value)
{
    return QDateTime::fromString(value.toString(), Qt::ISODate);
}

QString displayTime(const QLocale& locale, const QDateTime& utc)
{
    if (!utc.isValid()) {
        return missing;
    }
    const auto local = utc.toLocalTime();
    return locale.toString(local.date(), QLocale::ShortFormat) + QLatin1Char(' ') +
        locale.toString(local.time(), QStringLiteral("HH:mm:ss"));
}

} // namespace

SatTrackerPage::SatTrackerPage(QSettings& settings, QWidget* parent)
    : QWidget(parent), settings_(settings),
      latitude_(loadCoordinate(settings, latitudeSetting, -90.0, 90.0)),
      longitude_(loadCoordinate(settings, longitudeSetting, -180.0, 180.0)),
      altitudeM_(loadCoordinate(settings, altitudeSetting, -500.0, 10000.0)),
      satelliteName_(reading("satSatellite")),
      minimumElevation_(coordinate("satMinimumElevation", 0.0, 90.0, 1,
                                   settings.value(minimumElevationSetting, 0).toDouble(), QStringLiteral("°"))),
      observerLocation_(reading("satObserverLocation")),
      status_(reading("satDataStatus")), azimuth_(reading("satAzimuth")),
      elevation_(reading("satElevation")), range_(reading("satRange")), rangeRate_(reading("satRangeRate")),
      dataAge_(reading("satElementsAge")), sampleTime_(reading("satSampleTime")),
      activePass_(reading("satActivePass")), nextPass_(reading("satNextPass")),
      transponderProfiles_(new QTableWidget(0, 4)), transponderEmpty_(reading("satTransponderEmpty")),
      satelliteId_(settings.value(satelliteSetting, defaultSatelliteId).toInt())
{
    setObjectName(QStringLiteral("satTrackerPage"));
    if (satelliteId_ <= 0 || satelliteId_ > 999999999) {
        satelliteId_ = defaultSatelliteId;
    }
    auto satelliteFont = satelliteName_->font();
    satelliteFont.setBold(true);
    satelliteName_->setFont(satelliteFont);
    satelliteName_->setWordWrap(true);
    updateSatelliteName();

    auto* pageLayout = new QVBoxLayout(this);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    pageLayout->addWidget(scroll);
    auto* content = new QWidget;
    content->setObjectName(QStringLiteral("satTrackerContent"));
    content->setStyleSheet(trackerStyle);
    auto* layout = new QVBoxLayout(content);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    auto* selection = new QGroupBox;
    selection->setObjectName(QStringLiteral("satSelection"));
    auto* selectionLayout = new QGridLayout(selection);
    selectionLayout->setColumnStretch(1, 1);
    auto* satelliteLabel = new QLabel;
    auto* minimumElevationLabel = new QLabel;
    minimumElevationLabel->setBuddy(minimumElevation_);
    selectionLayout->addWidget(satelliteLabel, 0, 0);
    selectionLayout->addWidget(satelliteName_, 0, 1);
    auto* filterButton = new QPushButton;
    filterButton->setObjectName(QStringLiteral("satFilterOpen"));
    selectionLayout->addWidget(filterButton, 0, 2);
    selectionLayout->addWidget(minimumElevationLabel, 1, 0);
    selectionLayout->addWidget(minimumElevation_, 1, 1, Qt::AlignLeft);
    layout->addWidget(selection);

    auto* observer = new QGroupBox;
    auto* observerLayout = new QVBoxLayout(observer);
    observerLocation_->setWordWrap(true);
    observerLayout->addWidget(observerLocation_);
    layout->addWidget(observer);

    auto* telemetry = new QGroupBox;
    telemetry->setObjectName(QStringLiteral("satPosition"));
    auto* telemetryLayout = new QGridLayout(telemetry);
    telemetryLayout->setColumnStretch(1, 1);
    telemetryLayout->setColumnStretch(3, 1);
    auto* azimuthLabel = new QLabel;
    auto* elevationLabel = new QLabel;
    auto* rangeLabel = new QLabel;
    auto* rateLabel = new QLabel;
    auto* dataAgeLabel = new QLabel;
    auto* sampleTimeLabel = new QLabel;
    status_->setWordWrap(true);
    telemetryLayout->addWidget(status_, 0, 0, 1, 4);
    telemetryLayout->addWidget(azimuthLabel, 1, 0);
    telemetryLayout->addWidget(azimuth_, 1, 1);
    telemetryLayout->addWidget(elevationLabel, 1, 2);
    telemetryLayout->addWidget(elevation_, 1, 3);
    telemetryLayout->addWidget(rangeLabel, 2, 0);
    telemetryLayout->addWidget(range_, 2, 1);
    telemetryLayout->addWidget(rateLabel, 2, 2);
    telemetryLayout->addWidget(rangeRate_, 2, 3);
    telemetryLayout->addWidget(dataAgeLabel, 3, 0);
    telemetryLayout->addWidget(dataAge_, 3, 1);
    telemetryLayout->addWidget(sampleTimeLabel, 3, 2);
    telemetryLayout->addWidget(sampleTime_, 3, 3);
    layout->addWidget(telemetry);

    auto* passes = new QGroupBox;
    passes->setObjectName(QStringLiteral("satPasses"));
    auto* passesLayout = new QGridLayout(passes);
    auto* activeLabel = new QLabel;
    auto* nextLabel = new QLabel;
    activePass_->setWordWrap(true);
    nextPass_->setWordWrap(true);
    passesLayout->setColumnStretch(0, 1);
    passesLayout->setColumnStretch(1, 1);
    passesLayout->addWidget(activeLabel, 0, 0);
    passesLayout->addWidget(nextLabel, 0, 1);
    passesLayout->addWidget(activePass_, 1, 0, Qt::AlignTop);
    passesLayout->addWidget(nextPass_, 1, 1, Qt::AlignTop);
    layout->addWidget(passes);

    auto* transponders = new QGroupBox;
    transponders->setObjectName(QStringLiteral("satTransponders"));
    auto* transponderLayout = new QVBoxLayout(transponders);
    transponderProfiles_->setObjectName(QStringLiteral("satTransponderProfiles"));
    transponderProfiles_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    transponderProfiles_->setAlternatingRowColors(true);
    transponderProfiles_->setShowGrid(false);
    transponderProfiles_->setTextElideMode(Qt::ElideNone);
    transponderProfiles_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    transponderProfiles_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    transponderProfiles_->verticalHeader()->hide();
    transponderProfiles_->setMinimumHeight(124);
    transponderEmpty_->setWordWrap(true);
    transponderLayout->addWidget(transponderProfiles_, 1);
    transponderLayout->addWidget(transponderEmpty_);
    layout->addWidget(transponders, 1);
    layout->addStretch();
    scroll->setWidget(content);

    configureDelay_.setSingleShot(true);
    configureDelay_.setInterval(200);
    connect(&configureDelay_, &QTimer::timeout, this, &SatTrackerPage::sendConfiguration);
    connect(minimumElevation_, qOverload<double>(&QDoubleSpinBox::valueChanged),
            this, [this] { saveConfiguration(); });
    connect(&udp_, &QUdpSocket::readyRead, this, &SatTrackerPage::receiveDatagrams);
    connect(filterButton, &QPushButton::clicked, this, &SatTrackerPage::openFilter);

    retranslateOnLanguageChange(this, [=, this] {
        setLocale(QLocale());
        selection->setTitle(tr("Satellitenauswahl"));
        satelliteLabel->setText(tr("Satellit"));
        filterButton->setText(tr("Auswahl"));
        minimumElevationLabel->setText(tr("Mindest-Elevation"));
        observer->setTitle(tr("Beobachterstandort"));
        telemetry->setTitle(tr("Aktuelle Position"));
        azimuthLabel->setText(tr("Azimut"));
        elevationLabel->setText(tr("Elevation"));
        rangeLabel->setText(tr("Entfernung"));
        rateLabel->setText(tr("Radialgeschwindigkeit"));
        rangeRate_->setToolTip(tr("Positive Werte bedeuten, dass sich der Satellit entfernt."));
        dataAgeLabel->setText(tr("Alter der Bahndaten"));
        sampleTimeLabel->setText(tr("Berechnet (Ortszeit)"));
        passes->setTitle(tr("Überflüge (Ortszeit)"));
        activeLabel->setText(tr("Aktueller Überflug"));
        nextLabel->setText(tr("Nächster Überflug"));
        transponders->setTitle(tr("Transponder-Infos"));
        transponderProfiles_->setAccessibleName(transponders->title());
        transponderProfiles_->setHorizontalHeaderLabels({tr("Profil"), tr("Uplink"), tr("Downlink"), tr("Betriebsart")});
        transponderEmpty_->setText(tr("Keine Funkprofile für diesen Satelliten hinterlegt."));
        updateTransponders();
        updateReadings();
    });

    try {
        for (int attempt = 0; attempt < 16; ++attempt) {
            udp_.bindLoopback(0);
            if (!isReservedRadioPort(udp_.localPort())) {
                udp_.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 256 * 1024);
                tracker_ = std::make_unique<SatTracker>(udp_.localPort());
                if (tracker_->controlPort() == 0) {
                    tracker_.reset();
                    udp_.close();
                }
                break;
            }
            udp_.close();
        }
    } catch (const std::exception&) {
        udp_.close();
    }
    sendConfiguration();
    updateReadings();
    QTimer::singleShot(600, this, [this] {
        if (!receivedCatalog_) {
            sendConfiguration();
        }
    });
}

SatTrackerPage::~SatTrackerPage() = default;

void SatTrackerPage::editObserver()
{
    QDialog dialog(window());
    dialog.setObjectName(QStringLiteral("satObserverDialog"));
    dialog.setWindowTitle(tr("Beobachterstandort"));
    auto* form = new QFormLayout(&dialog);
    auto* latitude = coordinate("satLatitude", -90.0, 90.0, 5, latitude_, QStringLiteral("°"));
    auto* longitude = coordinate("satLongitude", -180.0, 180.0, 5, longitude_, QStringLiteral("°"));
    auto* altitude = coordinate("satAltitude", -500.0, 10000.0, 0, altitudeM_, QStringLiteral(" m"));
    form->addRow(tr("Breite"), latitude);
    form->addRow(tr("Länge"), longitude);
    form->addRow(tr("Höhe"), altitude);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        latitude_ = latitude->value();
        longitude_ = longitude->value();
        altitudeM_ = altitude->value();
        saveConfiguration();
    }
}

void SatTrackerPage::setObserverCoordinates(double latitude, double longitude)
{
    if (!std::isfinite(latitude) || !std::isfinite(longitude) || std::abs(latitude) > 90 || std::abs(longitude) > 180) {
        return;
    }
    if (latitude == latitude_ && longitude == longitude_) {
        return;
    }
    latitude_ = latitude;
    longitude_ = longitude;
    saveConfiguration();
}

void SatTrackerPage::publishMap()
{
    auto map = state_.value(QStringLiteral("map")).toObject();
    map.insert(QStringLiteral("observer"), QJsonArray{latitude_, longitude_});
    emit mapChanged(satelliteName_->text(), map);
}

void SatTrackerPage::openFilter()
{
    int pending = 0;
    QTimer timeout;
    timeout.setSingleShot(true);
    timeout.setInterval(5000);
    SatFilterDialog dialog(settings_, window());
    dialog.setCatalog(catalog_);
    dialog.setCurrentSatellite(satelliteId_);
    connect(this, &SatTrackerPage::catalogChanged, &dialog, &SatFilterDialog::setCatalog);
    const auto requestFailed = [&] {
        timeout.stop();
        pending = 0;
        dialog.setUpcomingFailed();
    };
    connect(&timeout, &QTimer::timeout, &dialog, requestFailed);
    connect(&dialog, &SatFilterDialog::upcomingRequested, &dialog, [&, requestFailed](const QJsonArray& ids) {
        upcomingSequence_ = upcomingSequence_ == std::numeric_limits<int>::max() ? 1 : upcomingSequence_ + 1;
        pending = upcomingSequence_;
        if (sendUpcoming(pending, ids)) {
            timeout.start();
        } else {
            requestFailed();
        }
    });
    connect(this, &SatTrackerPage::upcomingReceived, &dialog, [&](int request, const QJsonArray& ids) {
        if (pending == request) {
            timeout.stop();
            pending = 0;
            dialog.setUpcomingResult(ids);
        }
    });
    if (dialog.exec() == QDialog::Accepted && dialog.selectedSatellite() != satelliteId_) {
        satelliteId_ = dialog.selectedSatellite();
        updateSatelliteName();
        updateTransponders();
        saveConfiguration();
    }
}

void SatTrackerPage::saveConfiguration()
{
    settings_.setValue(latitudeSetting, latitude_);
    settings_.setValue(longitudeSetting, longitude_);
    settings_.setValue(altitudeSetting, altitudeM_);
    settings_.setValue(minimumElevationSetting, minimumElevation_->value());
    settings_.setValue(satelliteSetting, satelliteId_);
    state_ = {};
    configureDelay_.start();
    updateReadings();
}

QJsonObject SatTrackerPage::observerConfiguration() const
{
    return {{QStringLiteral("latitude"), latitude_}, {QStringLiteral("longitude"), longitude_},
            {QStringLiteral("altitudeM"), altitudeM_}};
}

void SatTrackerPage::sendConfiguration()
{
    if (!tracker_) {
        return;
    }
    const QJsonObject request{
        {QStringLiteral("v"), 1},
        {QStringLiteral("type"), QStringLiteral("configure")},
        {QStringLiteral("id"), satelliteId_},
        {QStringLiteral("observer"), observerConfiguration()},
        {QStringLiteral("minimumElevation"), minimumElevation_->value()}
    };
    try {
        udp_.send(QJsonDocument(request).toJson(QJsonDocument::Compact), tracker_->controlPort());
        sendFailed_ = false;
    } catch (const std::exception&) {
        sendFailed_ = true;
        updateReadings();
    }
}

bool SatTrackerPage::sendUpcoming(int request, const QJsonArray& ids)
{
    if (!tracker_) {
        return false;
    }
    const QJsonObject message{
        {QStringLiteral("v"), 1},
        {QStringLiteral("type"), QStringLiteral("upcoming")},
        {QStringLiteral("request"), request},
        {QStringLiteral("ids"), ids},
        {QStringLiteral("observer"), observerConfiguration()}
    };
    try {
        udp_.send(QJsonDocument(message).toJson(QJsonDocument::Compact), tracker_->controlPort());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void SatTrackerPage::receiveDatagrams()
{
    bool newState = false;
    while (udp_.hasPendingDatagrams()) {
        const auto packet = udp_.receiveDatagram(maxDatagramBytes + 1);
        if (!tracker_ || packet.senderAddress() != QHostAddress::LocalHost ||
            packet.senderPort() != tracker_->controlPort() || packet.data().size() > maxDatagramBytes) {
            continue;
        }
        const auto message = QJsonDocument::fromJson(packet.data()).object();
        if (message.value(QStringLiteral("v")).toInt() != 1) {
            continue;
        }
        const auto type = message.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("catalog")) {
            updateCatalog(message.value(QStringLiteral("satellites")).toArray());
            receivedCatalog_ = true;
        } else if (type == QStringLiteral("upcoming")) {
            const int request = message.value(QStringLiteral("request")).toInt();
            const auto ids = message.value(QStringLiteral("ids"));
            if (request > 0 && ids.isArray()) {
                emit upcomingReceived(request, ids.toArray());
            }
        } else if (type == QStringLiteral("state") && !configureDelay_.isActive() &&
                   message.value(QStringLiteral("id")).toInt() == satelliteId_) {
            state_ = message;
            newState = true;
        }
    }
    if (newState) {
        updateReadings();
    }
}

void SatTrackerPage::updateCatalog(const QJsonArray& satellites)
{
    if (receivedCatalog_ && catalog_ == satellites) {
        return;
    }
    catalog_ = satellites;
    const auto previousName = satelliteName_->text();
    updateSatelliteName();
    if (satelliteName_->text() != previousName) {
        publishMap();
    }
    emit catalogChanged(catalog_);
}

void SatTrackerPage::updateSatelliteName()
{
    auto name = satelliteCatalogName(satelliteId_);
    if (name.isEmpty()) {
        for (const auto& entry : catalog_) {
            const auto satellite = entry.toObject();
            if (satellite.value(QStringLiteral("id")).toInt() == satelliteId_) {
                name = satellite.value(QStringLiteral("name")).toString();
                break;
            }
        }
    }
    satelliteName_->setText(name.isEmpty() ? QStringLiteral("NORAD %1").arg(satelliteId_) : name);
}

void SatTrackerPage::updateTransponders()
{
    const auto profiles = satelliteRadioProfiles(satelliteId_);
    transponderProfiles_->setVisible(!profiles.isEmpty());
    transponderEmpty_->setVisible(profiles.isEmpty());
    transponderProfiles_->clearContents();
    transponderProfiles_->setRowCount(profiles.size());
    for (int row = 0; row < profiles.size(); ++row) {
        const auto& profile = profiles.at(row);
        auto title = profile.name.isEmpty() ? tr("Funkprofil") : profile.name;
        if (profile.status == QStringLiteral("active")) {
            title += QLatin1Char('\n') + tr("Aktiv laut Quelle");
        } else if (profile.status == QStringLiteral("inactive")) {
            title += QLatin1Char('\n') + tr("Inaktiv laut Quelle");
        } else if (profile.status == QStringLiteral("intermittent")) {
            title += QLatin1Char('\n') + tr("Zeitweise aktiv laut Quelle");
        } else if (profile.status == QStringLiteral("reentered")) {
            title += QLatin1Char('\n') + tr("Wiedereingetreten");
        }

        QStringList downlink{profile.downlink};
        if (!profile.beacon.isEmpty() && profile.beacon != profile.downlink) {
            downlink.append(tr("Bake %1").arg(profile.beacon));
        }
        QStringList modes{profile.mode, profile.modulation};
        if (!profile.ctcss.isEmpty()) {
            modes.append(QStringLiteral("CTCSS %1").arg(profile.ctcss));
        }
        if (profile.inverting.has_value()) {
            modes.append(*profile.inverting ? tr("Invertierend") : tr("Nicht invertierend"));
        }
        downlink.removeAll(QString());
        modes.removeAll(QString());
        const QStringList cells{title, profile.uplink, downlink.join(QLatin1Char('\n')), modes.join(QLatin1Char('\n'))};
        for (int column = 0; column < cells.size(); ++column) {
            const auto& value = cells.at(column);
            auto* item = new QTableWidgetItem(value.isEmpty() ? missing : value);
            item->setTextAlignment(Qt::AlignLeft | Qt::AlignTop);
            item->setToolTip(value);
            transponderProfiles_->setItem(row, column, item);
        }
    }
    transponderProfiles_->scrollToTop();
}

QString SatTrackerPage::statusText() const
{
    if (!tracker_) {
        return tr("Sat-Tracker konnte nicht gestartet werden.");
    }
    if (sendFailed_) {
        return tr("Verbindung zum Sat-Tracker fehlgeschlagen.");
    }
    const auto status = state_.value(QStringLiteral("status")).toString();
    if (status == QStringLiteral("ready")) {
        return tr("Aktuelle Bahndaten");
    }
    if (status == QStringLiteral("cached")) {
        return tr("Bahndaten aus dem Cache");
    }
    if (status == QStringLiteral("unavailable")) {
        return tr("Bahndaten konnten nicht geladen werden.");
    }
    if (status == QStringLiteral("no-elements")) {
        return tr("Keine verwendbaren Bahndaten für diesen Satelliten.");
    }
    if (status == QStringLiteral("error")) {
        return tr("Bahnberechnung fehlgeschlagen.");
    }
    return tr("Bahndaten werden geladen …");
}

QString SatTrackerPage::passText(const QJsonObject& pass) const
{
    if (pass.isEmpty()) {
        return missing;
    }
    const auto local = locale();
    return tr("Beginn %1\nMaximum %2 (%3°)\nEnde %4")
        .arg(displayTime(local, fromWireTime(pass.value(QStringLiteral("rise")))),
             displayTime(local, fromWireTime(pass.value(QStringLiteral("peak")))),
             local.toString(pass.value(QStringLiteral("peakElevation")).toDouble(), 'f', 1),
             displayTime(local, fromWireTime(pass.value(QStringLiteral("set")))));
}

void SatTrackerPage::updateReadings()
{
    const auto local = locale();
    observerLocation_->setText(tr("%1° Breite, %2° Länge, %3 m Höhe")
        .arg(local.toString(latitude_, 'f', 5), local.toString(longitude_, 'f', 5),
             local.toString(altitudeM_, 'f', 0)));
    const auto measurement = [this, &local](const char* field, int decimals, const QString& suffix) {
        const auto value = state_.value(QString::fromLatin1(field));
        return value.isDouble()
            ? local.toString(value.toDouble(), 'f', decimals) + suffix
            : missing;
    };
    QStringList details{statusText()};
    const auto source = sourceName(state_.value(QStringLiteral("source")).toString());
    if (!source.isEmpty()) {
        details.append(source);
    }
    if (state_.value(QStringLiteral("refreshing")).toBool() &&
        state_.value(QStringLiteral("status")).toString() != QStringLiteral("loading")) {
        details.append(tr("Bahndaten werden aktualisiert …"));
    }
    const auto errors = state_.value(QStringLiteral("feedErrors")).toObject();
    for (auto error = errors.constBegin(); error != errors.constEnd(); ++error) {
        const auto provider = sourceName(error.key());
        if (!provider.isEmpty()) {
            const int http = error.value().toInt();
            details.append(http >= 100 && http <= 599
                ? tr("Abruf bei %1 fehlgeschlagen (HTTP %2)").arg(provider, QString::number(http))
                : tr("Abruf bei %1 fehlgeschlagen").arg(provider));
        }
    }
    status_->setText(details.join(QStringLiteral(" · ")));
    azimuth_->setText(measurement("azimuth", 1, QStringLiteral("°")));
    elevation_->setText(measurement("elevation", 1, QStringLiteral("°")));
    range_->setText(measurement("rangeKm", 1, QStringLiteral(" km")));
    rangeRate_->setText(measurement("rangeRateKmS", 3, QStringLiteral(" km/s")));
    const auto sampleTime = fromWireTime(state_.value(QStringLiteral("time")));
    sampleTime_->setText(sampleTime.isValid()
        ? local.toString(sampleTime.toLocalTime().time(), QStringLiteral("HH:mm:ss")) : missing);
    sampleTime_->setToolTip(sampleTime.isValid() ? displayTime(local, sampleTime) : QString());

    const auto epoch = fromWireTime(state_.value(QStringLiteral("epoch")));
    if (epoch.isValid()) {
        const auto minutes = qMax<qint64>(0, epoch.secsTo(QDateTime::currentDateTimeUtc())) / 60;
        const auto age = minutes >= 1440
            ? tr("%1 d %2 h").arg(minutes / 1440).arg(minutes / 60 % 24)
            : tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
        dataAge_->setText(age);
        dataAge_->setToolTip(displayTime(local, epoch));
    } else {
        dataAge_->setText(missing);
        dataAge_->setToolTip(QString());
    }

    const auto passState = state_.value(QStringLiteral("passState")).toString();
    QString active = missing;
    QString next = missing;
    if (passState == QStringLiteral("continuous")) {
        active = tr("Durchgehend über der Mindest-Elevation");
    } else if (passState == QStringLiteral("bounded") || passState == QStringLiteral("none")) {
        active = passText(state_.value(QStringLiteral("active")).toObject());
        const auto nextPass = state_.value(QStringLiteral("next")).toObject();
        next = nextPass.isEmpty() ? tr("Kein Überflug im Vorhersagezeitraum") : passText(nextPass);
    }
    activePass_->setText(active);
    nextPass_->setText(next);
    publishMap();
}

} // namespace kmdigi
