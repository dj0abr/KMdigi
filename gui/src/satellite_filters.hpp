#pragma once

#include <QJsonArray>
#include <QList>
#include <QStringList>

#include <optional>

namespace kmdigi {

struct SatelliteFilters {
    QString name;
    bool radio = false;
    bool telemetry = false;
    QString mode;
    QString downlink;
    QString uplink;
    QString beacon;
};

struct SatelliteFilterMatch {
    int id;
    QString name;
    QStringList aliases;
};

struct SatelliteRadioProfile {
    QString name;
    QString mode;
    QString modulation;
    QString uplink;
    QString downlink;
    QString beacon;
    QString status;
    QString ctcss;
    std::optional<bool> inverting;
};

QList<SatelliteFilterMatch> matchSatellites(const QJsonArray& catalog, const SatelliteFilters& filters);
QString satelliteCatalogName(int id);
QList<SatelliteRadioProfile> satelliteRadioProfiles(int id);

} // namespace kmdigi
