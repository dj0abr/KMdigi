#include "satellite_filters.hpp"

#include <QCollator>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QResource>
#include <QSet>

#include <algorithm>
#include <array>
#include <utility>

static void initSatelliteFilterResources()
{
    Q_INIT_RESOURCE(sat_filter);
}

namespace kmdigi {
namespace {

enum class Use { Other, Radio, Telemetry };

struct SatelliteEntry {
    SatelliteFilterMatch match;
    QStringList searchFields;
    Use use;
    QJsonArray profiles;
};

QString searchKey(const QString& text)
{
    static const QRegularExpression separators(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    return text.normalized(QString::NormalizationForm_KD).toLower().remove(separators);
}

QString modeKey(const QString& text)
{
    static const QRegularExpression separators(QStringLiteral("[^a-z0-9]+"));
    return text.toLower().remove(separators);
}

QJsonObject readResource(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject{};
}

const QJsonObject& radioCatalog()
{
    static const auto satellites = [] {
        initSatelliteFilterResources();
        return readResource(QStringLiteral(":/sat_filter/radio-details.json")).value("satellites").toObject();
    }();
    return satellites;
}

int namePriority(const QJsonObject& satellite)
{
    if (!satellite.value("id").toString().startsWith(QStringLiteral("amsat-")))
        return 0;
    static const QRegularExpression amateurName(QStringLiteral(R"(^[A-Z]{1,3}-[0-9]+$)"));
    return amateurName.match(satellite.value("name").toString()).hasMatch() ? 1 : 2;
}

QList<SatelliteEntry> readCatalog()
{
    const auto& radio = radioCatalog();
    const auto catalog = readResource(QStringLiteral(":/sat_filter/satellites.json"));

    QHash<int, QList<QJsonObject>> groups;
    const auto satellites = catalog.value("satellites").toArray();
    for (const auto& entry : satellites) {
        const auto satellite = entry.toObject();
        const int id = satellite.value("catalogNumber").toInt();
        if (id > 0 && !satellite.contains("trackingUnavailable"))
            groups[id].append(satellite);
    }

    const auto radioUse = catalog.value("radioUse").toObject();
    QHash<int, Use> uses;
    const auto telemetry = radioUse.value("telemetry").toArray();
    for (const auto& id : telemetry)
        uses.insert(id.toInt(), Use::Telemetry);
    const auto twoWay = radioUse.value("twoWay").toArray();
    for (const auto& id : twoWay)
        uses.insert(id.toInt(), Use::Radio);

    QList<SatelliteEntry> result;
    for (auto group = groups.begin(); group != groups.end(); ++group) {
        auto& names = group.value();
        std::stable_sort(names.begin(), names.end(), [](const auto& left, const auto& right) {
            return namePriority(left) < namePriority(right);
        });
        const int id = group.key();
        const auto idText = QString::number(id);
        const auto primary = names.first();
        const auto name = primary.value("name").toString();
        SatelliteEntry entry{{id, name, {}}, {searchKey(name), searchKey(primary.value("catalogLabel").toString()), idText},
                             uses.value(id, Use::Other), radio.value(idText).toObject().value("profiles").toArray()};
        QSet<QString> seen{name};
        for (const auto& satellite : names) {
            for (const auto& alternate : {satellite.value("name").toString(), satellite.value("alias").toString()}) {
                if (!alternate.isEmpty() && !seen.contains(alternate)) {
                    seen.insert(alternate);
                    entry.match.aliases.append(alternate);
                    entry.searchFields.append(searchKey(alternate));
                }
            }
        }
        result.append(std::move(entry));
    }

    QCollator collator(QLocale(QLocale::English, QLocale::UnitedStates));
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    const QRegularExpression accents(QStringLiteral(R"(\p{M}+)"));
    std::sort(result.begin(), result.end(), [&](const auto& left, const auto& right) {
        const auto leftName = left.match.name.normalized(QString::NormalizationForm_D).remove(accents);
        const auto rightName = right.match.name.normalized(QString::NormalizationForm_D).remove(accents);
        const int order = collator.compare(leftName, rightName);
        return order == 0 ? left.match.id < right.match.id : order < 0;
    });
    return result;
}

const QList<SatelliteEntry>& satelliteEntries()
{
    static const auto entries = readCatalog();
    return entries;
}

struct Band {
    const char* name;
    double lower;
    double upper;
};

const Band* findBand(const QString& name)
{
    static constexpr std::array<Band, 6> bands{{
        {"10m", 28, 29.7}, {"2m", 144, 146}, {"70cm", 430, 440},
        {"23cm", 1240, 1300}, {"13cm", 2300, 2450}, {"3cm", 10000, 10500},
    }};
    const auto key = name.trimmed().toLower();
    const auto band = std::find_if(bands.begin(), bands.end(), [&](const auto& entry) {
        return key == QLatin1String(entry.name);
    });
    return band == bands.end() ? nullptr : &*band;
}

bool inBand(const QString& frequencies, const Band& band)
{
    static const QRegularExpression frequency(QStringLiteral(R"(^\s*(\d+(?:\.\d+)?)\s*\*?(?:\s*[-–—]\s*(\d+(?:\.\d+)?))?)"));
    const auto channels = frequencies.split(QLatin1Char('/'));
    return std::any_of(channels.begin(), channels.end(), [&](const auto& channel) {
        const auto match = frequency.match(channel);
        if (!match.hasMatch())
            return false;
        const double first = match.captured(1).toDouble();
        const double last = match.capturedLength(2) > 0 ? match.captured(2).toDouble() : first;
        return std::max(first, last) >= band.lower && std::min(first, last) <= band.upper;
    });
}

bool isTelemetry(const QJsonObject& profile, Use use)
{
    static const QRegularExpression telemetryLabel(QStringLiteral(R"(telemetry|beacon|telemetrie|\bbake\b)"),
                                                   QRegularExpression::CaseInsensitiveOption);
    const auto description = profile.value("name").toString() + QLatin1Char(' ') + profile.value("mode").toString();
    return telemetryLabel.match(description).hasMatch()
        || (use == Use::Telemetry && profile.value("uplink").toString().isEmpty());
}

QString withUnit(const QJsonValue& value, QLatin1String unit)
{
    const auto text = value.toString().trimmed();
    return text.isEmpty() ? QString{} : text + unit;
}

} // namespace

QList<SatelliteFilterMatch> matchSatellites(const QJsonArray& catalog, const SatelliteFilters& filters)
{
    QSet<int> available;
    for (const auto& value : catalog) {
        const auto row = value.toObject();
        if (row.value("available").toBool(true))
            available.insert(row.value("id").toInt());
    }

    static const QRegularExpression whitespace(QStringLiteral(R"(\s+)"), QRegularExpression::UseUnicodePropertiesOption);
    auto terms = filters.name.split(whitespace, Qt::SkipEmptyParts);
    for (auto& term : terms)
        term = searchKey(term);
    terms.removeAll(QString{});

    const auto mode = modeKey(filters.mode);
    const auto* downlink = findBand(filters.downlink);
    const auto* uplink = findBand(filters.uplink);
    const auto* beacon = findBand(filters.beacon);

    QList<SatelliteFilterMatch> matches;
    for (const auto& entry : satelliteEntries()) {
        if (!available.contains(entry.match.id))
            continue;
        if ((filters.radio || filters.telemetry)
            && !(filters.radio && entry.use == Use::Radio) && !(filters.telemetry && entry.use == Use::Telemetry))
            continue;
        if (!std::all_of(terms.cbegin(), terms.cend(), [&](const auto& term) {
                return std::any_of(entry.searchFields.cbegin(), entry.searchFields.cend(), [&](const auto& field) {
                    return field.contains(term);
                });
            }))
            continue;
        if (!entry.profiles.isEmpty() && std::all_of(entry.profiles.begin(), entry.profiles.end(), [](const auto& profile) {
                return profile.toObject().value("status").toString() == QStringLiteral("inactive");
            }))
            continue;
        if ((downlink || uplink || beacon || !mode.isEmpty())
            && !std::any_of(entry.profiles.begin(), entry.profiles.end(), [&](const auto& value) {
                const auto profile = value.toObject();
                return (mode.isEmpty() || modeKey(profile.value("mode").toString()).contains(mode)
                            || modeKey(profile.value("modulation").toString()).contains(mode))
                    && (!downlink || inBand(profile.value("downlink").toString(), *downlink))
                    && (!uplink || inBand(profile.value("uplink").toString(), *uplink))
                    && (!beacon || inBand(profile.value("beacon").toString(), *beacon)
                            || (isTelemetry(profile, entry.use) && inBand(profile.value("downlink").toString(), *beacon)));
            }))
            continue;
        matches.append(entry.match);
    }
    return matches;
}

QString satelliteCatalogName(int id)
{
    const auto& entries = satelliteEntries();
    const auto entry = std::find_if(entries.cbegin(), entries.cend(), [id](const auto& satellite) {
        return satellite.match.id == id;
    });
    return entry == entries.cend() ? QString{} : entry->match.name;
}

QList<SatelliteRadioProfile> satelliteRadioProfiles(int id)
{
    const auto profiles = radioCatalog().value(QString::number(id)).toObject().value("profiles").toArray();
    QList<SatelliteRadioProfile> result;
    result.reserve(profiles.size());
    for (const auto& value : profiles) {
        const auto profile = value.toObject();
        const auto inverting = profile.value("inverting");
        result.append(SatelliteRadioProfile{
            profile.value("name").toString(), profile.value("mode").toString(), profile.value("modulation").toString(),
            withUnit(profile.value("uplink"), QLatin1String(" MHz")),
            withUnit(profile.value("downlink"), QLatin1String(" MHz")),
            withUnit(profile.value("beacon"), QLatin1String(" MHz")), profile.value("status").toString(),
            withUnit(profile.value("ctcss"), QLatin1String(" Hz")),
            inverting.isBool() ? std::optional<bool>(inverting.toBool()) : std::nullopt,
        });
    }
    return result;
}

} // namespace kmdigi
