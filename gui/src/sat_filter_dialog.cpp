#include "sat_filter_dialog.hpp"
#include "language.hpp"
#include "satellite_filters.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace kmdigi {
namespace {

constexpr int upcomingRefreshMs = 60 * 1000;
const auto filterPath = QStringLiteral("satTracker/filter/");

SatelliteFilters amateurRadioOnly()
{
    SatelliteFilters filters;
    filters.radio = true;
    return filters;
}

QComboBox* bandSelector(const QString& name)
{
    auto* choice = new QComboBox;
    choice->setObjectName(name);
    choice->addItem(QString(), QString());
    choice->addItem(QStringLiteral("10 m"), QStringLiteral("10m"));
    choice->addItem(QStringLiteral("2 m"), QStringLiteral("2m"));
    choice->addItem(QStringLiteral("70 cm"), QStringLiteral("70cm"));
    choice->addItem(QStringLiteral("23 cm"), QStringLiteral("23cm"));
    choice->addItem(QStringLiteral("13 cm"), QStringLiteral("13cm"));
    choice->addItem(QStringLiteral("3 cm"), QStringLiteral("3cm"));
    return choice;
}

QLabel* fieldLabel(QWidget* field)
{
    auto* label = new QLabel;
    label->setBuddy(field);
    return label;
}

} // namespace

SatFilterDialog::SatFilterDialog(QSettings& settings, QWidget* parent)
    : QDialog(parent), settings_(settings), upcoming_(new QPushButton), filterPanel_(new QFrame),
      name_(new QLineEdit), radio_(new QCheckBox),
      telemetry_(new QCheckBox), mode_(new QLineEdit), downlink_(bandSelector(QStringLiteral("satFilterDownlink"))),
      uplink_(bandSelector(QStringLiteral("satFilterUplink"))), beacon_(bandSelector(QStringLiteral("satFilterBeacon"))),
      count_(new QLabel), results_(new QTableWidget(0, 3)), choose_(new QPushButton)
{
    setObjectName(QStringLiteral("satFilterDialog"));
    resize(690, 530);
    upcoming_->setObjectName(QStringLiteral("satFilterUpcoming"));
    upcoming_->setCheckable(true);
    upcoming_->setAutoDefault(false);
    upcoming_->setStyleSheet(QStringLiteral(
        "QPushButton:checked { background: #255763; border-color: #528e99; color: #e6fffa; }"
        "QPushButton:checked:focus { border-color: #a1e2df; }"));
    name_->setObjectName(QStringLiteral("satFilterName"));
    radio_->setObjectName(QStringLiteral("satFilterRadio"));
    telemetry_->setObjectName(QStringLiteral("satFilterTelemetry"));
    mode_->setObjectName(QStringLiteral("satFilterMode"));
    count_->setObjectName(QStringLiteral("satFilterCount"));
    results_->setObjectName(QStringLiteral("satFilterResults"));
    choose_->setObjectName(QStringLiteral("satFilterChoose"));

    name_->setClearButtonEnabled(true);
    mode_->setClearButtonEnabled(true);
    name_->setText(settings_.value(filterPath + QStringLiteral("name")).toString());
    radio_->setChecked(settings_.value(filterPath + QStringLiteral("radio")).toBool());
    telemetry_->setChecked(settings_.value(filterPath + QStringLiteral("telemetry")).toBool());
    mode_->setText(settings_.value(filterPath + QStringLiteral("mode")).toString());
    downlink_->setCurrentIndex(qMax(0, downlink_->findData(settings_.value(filterPath + QStringLiteral("downlink")))));
    uplink_->setCurrentIndex(qMax(0, uplink_->findData(settings_.value(filterPath + QStringLiteral("uplink")))));
    beacon_->setCurrentIndex(qMax(0, beacon_->findData(settings_.value(filterPath + QStringLiteral("beacon")))));

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(upcoming_, 0, Qt::AlignLeft);
    filterPanel_->setObjectName(QStringLiteral("panel"));
    auto* fields = new QFormLayout(filterPanel_);
    auto* nameLabel = fieldLabel(name_);
    fields->addRow(nameLabel, name_);
    auto* radioLabel = new QLabel;
    auto* usage = new QHBoxLayout;
    usage->addWidget(radio_);
    usage->addWidget(telemetry_);
    usage->addStretch();
    fields->addRow(radioLabel, usage);
    auto* modeLabel = fieldLabel(mode_);
    fields->addRow(modeLabel, mode_);
    auto* bands = new QGridLayout;
    auto* downlinkLabel = fieldLabel(downlink_);
    auto* uplinkLabel = fieldLabel(uplink_);
    auto* beaconLabel = fieldLabel(beacon_);
    bands->addWidget(downlinkLabel, 0, 0);
    bands->addWidget(uplinkLabel, 0, 1);
    bands->addWidget(beaconLabel, 0, 2);
    bands->addWidget(downlink_, 1, 0);
    bands->addWidget(uplink_, 1, 1);
    bands->addWidget(beacon_, 1, 2);
    for (int column = 0; column < 3; ++column) {
        bands->setColumnStretch(column, 1);
    }
    fields->addRow(bands);
    layout->addWidget(filterPanel_);

    auto* feedback = new QHBoxLayout;
    auto* reset = new QPushButton;
    reset->setObjectName(QStringLiteral("satFilterReset"));
    reset->setAutoDefault(false);
    feedback->addWidget(count_, 1);
    feedback->addWidget(reset);
    layout->addLayout(feedback);

    results_->setSelectionBehavior(QAbstractItemView::SelectRows);
    results_->setSelectionMode(QAbstractItemView::SingleSelection);
    results_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results_->setAlternatingRowColors(true);
    results_->setShowGrid(false);
    results_->verticalHeader()->hide();
    auto* columns = results_->horizontalHeader();
    columns->setSectionResizeMode(0, QHeaderView::Stretch);
    columns->setSectionResizeMode(1, QHeaderView::Stretch);
    columns->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(results_, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->addButton(choose_, QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    choose_->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &SatFilterDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SatFilterDialog::reject);
    connect(this, &QDialog::finished, this, &SatFilterDialog::saveFilters);
    connect(results_, &QTableWidget::itemSelectionChanged, this, [this] {
        choose_->setEnabled(selectedSatellite() != 0);
    });
    connect(results_, &QTableWidget::cellDoubleClicked, this, [this](int row) {
        results_->selectRow(row);
        accept();
    });

    for (auto* filter : {name_, mode_}) {
        connect(filter, &QLineEdit::textChanged, this, &SatFilterDialog::updateResults);
    }
    for (auto* filter : {radio_, telemetry_}) {
        connect(filter, &QCheckBox::toggled, this, &SatFilterDialog::updateResults);
    }
    for (auto* filter : {downlink_, uplink_, beacon_}) {
        connect(filter, qOverload<int>(&QComboBox::currentIndexChanged), this, &SatFilterDialog::updateResults);
    }
    upcomingRefresh_.setInterval(upcomingRefreshMs);
    connect(&upcomingRefresh_, &QTimer::timeout, this, [this] {
        if (upcomingState_ != UpcomingState::Pending) {
            requestUpcoming(true);
        }
    });
    connect(upcoming_, &QPushButton::toggled, this, &SatFilterDialog::setUpcomingActive);
    connect(reset, &QPushButton::clicked, this, [this] {
        const QSignalBlocker blockUpcoming(upcoming_);
        const QSignalBlocker blockName(name_), blockRadio(radio_), blockTelemetry(telemetry_), blockMode(mode_);
        const QSignalBlocker blockDownlink(downlink_), blockUplink(uplink_), blockBeacon(beacon_);
        name_->clear();
        radio_->setChecked(false);
        telemetry_->setChecked(false);
        mode_->clear();
        downlink_->setCurrentIndex(0);
        uplink_->setCurrentIndex(0);
        beacon_->setCurrentIndex(0);
        upcoming_->setChecked(false);
        setUpcomingActive(false);
        name_->setFocus();
    });

    retranslateOnLanguageChange(this, [=, this] {
        setWindowTitle(tr("Satelliten filtern und auswählen"));
        upcoming_->setText(tr("AFU in der nächsten Stunde"));
        upcoming_->setToolTip(tr("Zeigt AFU-Satelliten, die am Beobachterstandort in der nächsten Stunde über 20° Elevation stehen."));
        nameLabel->setText(tr("Satellit suchen"));
        name_->setPlaceholderText(tr("Name, Alias oder NORAD"));
        radioLabel->setText(tr("Funknutzung"));
        radio_->setText(tr("AFU-Funkbetrieb"));
        telemetry_->setText(tr("Telemetrie oder Bake"));
        modeLabel->setText(tr("Betriebsart"));
        mode_->setPlaceholderText(tr("z. B. FM, SSB, APRS, AX.25"));
        downlinkLabel->setText(tr("Downlink"));
        uplinkLabel->setText(tr("Uplink"));
        beaconLabel->setText(tr("Bake / Telemetrie"));
        for (auto* filter : {downlink_, uplink_, beacon_}) {
            filter->setItemText(0, tr("Alle"));
        }
        reset->setText(tr("Filter zurücksetzen"));
        results_->setAccessibleName(tr("Satellitentreffer"));
        results_->setHorizontalHeaderLabels({tr("Name"), tr("Aliasnamen"), tr("NORAD")});
        choose_->setText(tr("Auswählen"));
        updateCount();
    });
    name_->setFocus();
    choose_->setEnabled(false);
}

void SatFilterDialog::setCatalog(const QJsonArray& catalog)
{
    if (catalog_ != catalog) {
        catalog_ = catalog;
        if (upcoming_->isChecked()) {
            requestUpcoming();
        } else {
            updateResults();
        }
    }
}

void SatFilterDialog::setCurrentSatellite(int id)
{
    currentSatellite_ = id;
    results_->clearSelection();
    updateResults();
}

void SatFilterDialog::setUpcomingResult(const QJsonArray& ids)
{
    if (!upcoming_->isChecked() || upcomingState_ != UpcomingState::Pending) {
        return;
    }
    QSet<int> matches;
    for (const auto& value : ids) {
        const int id = value.toInt();
        if (id > 0) {
            matches.insert(id);
        }
    }

    upcomingState_ = UpcomingState::Ready;
    if (matches == upcomingIds_) {
        updateCount();
    } else {
        upcomingIds_ = std::move(matches);
        updateResults();
    }
}

void SatFilterDialog::setUpcomingFailed()
{
    if (!upcoming_->isChecked() || upcomingState_ != UpcomingState::Pending) {
        return;
    }
    upcomingState_ = UpcomingState::Failed;
    upcomingIds_.clear();
    updateResults();
}

int SatFilterDialog::selectedSatellite() const
{
    const auto selected = results_->selectionModel()->selectedRows();
    return selected.isEmpty() ? 0 : selected.front().data(Qt::UserRole).toInt();
}

void SatFilterDialog::accept()
{
    if (selectedSatellite() != 0) {
        QDialog::accept();
    }
}

SatelliteFilters SatFilterDialog::filters() const
{
    return {name_->text().trimmed(), radio_->isChecked(), telemetry_->isChecked(), mode_->text().trimmed(),
            downlink_->currentData().toString(), uplink_->currentData().toString(), beacon_->currentData().toString()};
}

void SatFilterDialog::saveFilters()
{
    const auto current = filters();
    settings_.setValue(filterPath + QStringLiteral("name"), current.name);
    settings_.setValue(filterPath + QStringLiteral("radio"), current.radio);
    settings_.setValue(filterPath + QStringLiteral("telemetry"), current.telemetry);
    settings_.setValue(filterPath + QStringLiteral("mode"), current.mode);
    settings_.setValue(filterPath + QStringLiteral("downlink"), current.downlink);
    settings_.setValue(filterPath + QStringLiteral("uplink"), current.uplink);
    settings_.setValue(filterPath + QStringLiteral("beacon"), current.beacon);
}

void SatFilterDialog::setUpcomingActive(bool active)
{
    filterPanel_->setEnabled(!active);
    if (active) {
        upcomingRefresh_.start();
        requestUpcoming();
    } else {
        upcomingRefresh_.stop();
        upcomingIds_.clear();
        updateResults();
    }
}

void SatFilterDialog::requestUpcoming(bool keepResults)
{
    QJsonArray ids;
    const auto candidates = matchSatellites(catalog_, amateurRadioOnly());
    for (const auto& candidate : candidates) {
        ids.append(candidate.id);
    }

    upcomingState_ = ids.isEmpty() ? UpcomingState::Ready : UpcomingState::Pending;
    if (keepResults && !ids.isEmpty()) {
        updateCount();
    } else {
        upcomingIds_.clear();
        updateResults();
    }
    if (!ids.isEmpty()) {
        emit upcomingRequested(ids);
    }
}

void SatFilterDialog::updateResults()
{
    const bool upcoming = upcoming_->isChecked();
    auto matches = matchSatellites(catalog_, upcoming ? amateurRadioOnly() : filters());
    if (upcoming) {
        const auto firstExcluded = std::remove_if(matches.begin(), matches.end(), [this](const auto& match) {
            return !upcomingIds_.contains(match.id);
        });
        matches.erase(firstExcluded, matches.end());
    }
    const int previous = selectedSatellite();
    const QSignalBlocker blockSelection(results_);
    results_->clearSelection();
    results_->clearContents();
    results_->setRowCount(matches.size());
    int previousRow = -1;
    int currentRow = -1;
    for (int row = 0; row < matches.size(); ++row) {
        const auto& match = matches.at(row);
        const auto aliases = match.aliases.join(QStringLiteral(" · "));
        auto* name = new QTableWidgetItem(match.name);
        name->setData(Qt::UserRole, match.id);
        name->setToolTip(match.name);
        auto* alias = new QTableWidgetItem(aliases);
        alias->setToolTip(aliases);
        auto* norad = new QTableWidgetItem(QString::number(match.id));
        norad->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        results_->setItem(row, 0, name);
        results_->setItem(row, 1, alias);
        results_->setItem(row, 2, norad);
        if (match.id == previous) {
            previousRow = row;
        }
        if (match.id == currentSatellite_) {
            currentRow = row;
        }
    }

    const int selectedRow = previousRow >= 0 ? previousRow : currentRow;
    if (selectedRow >= 0) {
        results_->setCurrentCell(selectedRow, 0);
    }
    choose_->setEnabled(selectedRow >= 0);
    updateCount();
}

void SatFilterDialog::updateCount()
{
    const bool upcoming = upcoming_->isChecked();
    if (upcoming && upcomingState_ == UpcomingState::Pending) {
        count_->setText(tr("Überflüge werden berechnet …"));
        return;
    }
    if (upcoming && upcomingState_ == UpcomingState::Failed) {
        count_->setText(tr("Überflüge konnten nicht berechnet werden."));
        return;
    }
    const int count = results_->rowCount();
    if (count > 0) {
        count_->setText(tr("%n Treffer", nullptr, count));
        return;
    }
    const bool hasSatellites = std::any_of(catalog_.cbegin(), catalog_.cend(), [](const QJsonValue& entry) {
        const auto satellite = entry.toObject();
        return satellite.value("id").toInt() > 0 && satellite.value("available").toBool(true);
    });
    if (!hasSatellites) {
        count_->setText(tr("Noch keine Satelliten verfügbar."));
    } else if (upcoming) {
        count_->setText(tr("Keine AFU-Satelliten über 20° in der nächsten Stunde."));
    } else {
        count_->setText(tr("Keine Satelliten passen zu diesen Filtern."));
    }
}

} // namespace kmdigi
