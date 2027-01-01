#include "tracker.hpp"

#include <libsgp4/CoordTopocentric.h>
#include <libsgp4/Eci.h>
#include <libsgp4/Observer.h>
#include <libsgp4/SGP4.h>

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkDatagram>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kmdigi {
namespace {

constexpr qint64 second = 1000;
constexpr qint64 minute = 60 * second;
constexpr qint64 day = 24 * 60 * minute;
constexpr qint64 predictionHorizon = 7 * day;
constexpr qint64 maxElementAge = 14 * day;
constexpr qint64 staleElementAge = 3 * day;
constexpr int maxFeedBytes = 1024 * 1024;
constexpr int maxDatagramBytes = 32 * 1024;
constexpr int issId = 25544;
constexpr int qo100Id = 43700;
const QByteArray csvHeader = "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,"
                             "ARG_OF_PERICENTER,MEAN_ANOMALY,EPHEMERIS_TYPE,CLASSIFICATION_TYPE,NORAD_CAT_ID,"
                             "ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,MEAN_MOTION_DOT,MEAN_MOTION_DDOT";
const libsgp4::DateTime unixEpoch(1970, 1, 1);

struct Station {
    double latitude = 0;
    double longitude = 0;
    double altitudeM = 0;

    bool operator==(const Station& other) const
    {
        return latitude == other.latitude && longitude == other.longitude && altitudeM == other.altitudeM;
    }

    libsgp4::Observer observer() const
    {
        return libsgp4::Observer(latitude, longitude, altitudeM / 1000);
    }
};

std::optional<Station> parseStation(const QJsonValue& coordinates)
{
    const auto fields = coordinates.toObject();
    if (!fields.value("latitude").isDouble() || !fields.value("longitude").isDouble()
        || !fields.value("altitudeM").isDouble())
        return std::nullopt;
    const Station station{fields.value("latitude").toDouble(), fields.value("longitude").toDouble(),
                          fields.value("altitudeM").toDouble()};
    if (std::abs(station.latitude) > 90 || std::abs(station.longitude) > 180
        || station.altitudeM < -500 || station.altitudeM > 10000)
        return std::nullopt;
    return station;
}

struct Pass {
    qint64 rise = 0;
    qint64 peak = 0;
    qint64 set = 0;
    double peakElevation = 0;
};

QString isoUtc(qint64 milliseconds)
{
    return QDateTime::fromMSecsSinceEpoch(milliseconds, Qt::UTC).toString(Qt::ISODateWithMs);
}

QJsonValue passJson(const std::optional<Pass>& pass)
{
    if (!pass)
        return QJsonValue::Null;
    return QJsonObject{{"rise", isoUtc(pass->rise)}, {"peak", isoUtc(pass->peak)},
                       {"set", isoUtc(pass->set)}, {"peakElevation", pass->peakElevation}};
}

bool usableEpoch(qint64 epoch, qint64 now)
{
    return epoch >= now - maxElementAge && epoch <= now + day;
}

struct Element {
    libsgp4::Tle tle;
    qint64 epochMs;
    int epochRemainderNs;

    auto epoch() const { return std::pair{epochMs, epochRemainderNs}; }
};

using ElementMap = std::map<int, Element>;

void addElement(ElementMap& elements, QByteArrayList fields, qint64 now)
{
    if (fields.size() != 17)
        return;
    const auto& idField = fields[11];
    if (idField.isEmpty() || idField.size() > 9 || idField.front() == '0'
        || !std::all_of(idField.cbegin(), idField.cend(), [](char ch) { return ch >= '0' && ch <= '9'; }))
        return;
    const int id = idField.toInt();
    static const QRegularExpression epochPattern(QStringLiteral(
        "\\A(\\d{4}-\\d{2}-\\d{2}T(?:[01]\\d|2[0-3]):[0-5]\\d:[0-5]\\d)(?:\\.(\\d{1,9}))?(?:Z|\\+00:00)?\\z"));
    const auto match = epochPattern.match(QString::fromLatin1(fields[2]));
    if (!match.hasMatch())
        return;
    const auto start = QDateTime::fromString(match.captured(1) + QLatin1Char('Z'), Qt::ISODate);
    if (!start.isValid())
        return;
    const auto fraction = match.captured(2).leftJustified(9, QLatin1Char('0')).toInt();
    const auto epoch = start.toMSecsSinceEpoch() + fraction / 1000000;
    if (!usableEpoch(epoch, now))
        return;

    // Keep the original precision for choosing the newer source. SGP4 itself uses microseconds.
    fields[2] = match.captured(1).toLatin1();
    if (!match.captured(2).isEmpty())
        fields[2] += '.' + match.captured(2).left(6).toLatin1();
    try {
        Element element{libsgp4::Tle::FromCsv(fields.join(',').toStdString()), epoch, fraction % 1000000};
        const auto old = elements.find(id);
        if (old == elements.end() || element.epoch() > old->second.epoch())
            elements.insert_or_assign(id, std::move(element));
    } catch (const std::exception&) {
        // A malformed row doesn't invalidate the other satellites in the snapshot.
    }
}

ElementMap parseCelesTrak(const QByteArray& data, qint64 now)
{
    ElementMap elements;
    const auto lines = data.split('\n');
    if (lines.isEmpty())
        return elements;
    QByteArray header = lines.front().trimmed();
    if (header.startsWith("\xEF\xBB\xBF"))
        header.remove(0, 3);
    if (header != csvHeader)
        return elements;

    for (auto line = std::next(lines.cbegin()); line != lines.cend(); ++line) {
        if (QThread::currentThread()->isInterruptionRequested())
            break;
        if (!line->isEmpty() && line->size() <= 1024)
            addElement(elements, line->trimmed().split(','), now);
    }
    return elements;
}

ElementMap parseAmsat(const QByteArray& data, qint64 now)
{
    ElementMap elements;
    const auto rows = QJsonDocument::fromJson(data).array();
    constexpr const char* names[] = {"MEAN_MOTION", "ECCENTRICITY", "INCLINATION", "RA_OF_ASC_NODE",
                                     "ARG_OF_PERICENTER", "MEAN_ANOMALY", "BSTAR", "MEAN_MOTION_DOT",
                                     "MEAN_MOTION_DDOT"};
    constexpr int columns[] = {3, 4, 5, 6, 7, 8, 14, 15, 16};
    for (const auto& value : rows) {
        if (QThread::currentThread()->isInterruptionRequested())
            break;
        const auto row = value.toObject();
        if (row.isEmpty())
            continue;
        QByteArrayList fields{row.value("OBJECT_NAME").toString().simplified().left(160).toUtf8().replace(',', ' '),
                              row.value("OBJECT_ID").toString().simplified().left(40).toUtf8().replace(',', ' '),
                              row.value("EPOCH").toString().toLatin1(), {}, {}, {}, {}, {}, {}, "0", "U", {},
                              "0", "0", {}, {}, {}};
        const auto id = row.value("NORAD_CAT_ID");
        fields[11] = id.isString() ? id.toString().toLatin1() : QByteArray::number(id.toInt(-1));
        bool valid = true;
        for (std::size_t index = 0; index < std::size(names); ++index) {
            const auto field = row.value(names[index]);
            bool numeric = field.isDouble();
            const auto number = numeric ? field.toDouble() : field.toString().toDouble(&numeric);
            if (!numeric || !std::isfinite(number)) {
                valid = false;
                break;
            }
            fields[columns[index]] = QByteArray::number(number, 'g', 17);
        }
        if (valid)
            addElement(elements, std::move(fields), now);
    }
    return elements;
}

struct Feed {
    const char* name;
    const char* url;
    const char* cacheFile;
    const char* mediaType;
    qint64 interval;
    ElementMap (*parse)(const QByteArray&, qint64);
    bool pauseOnDenial;
    ElementMap elements{};
    QByteArray data{};
    QNetworkReply* reply = nullptr;
    qint64 cacheTime = 0;
    qint64 lastAttempt = 0;
    qint64 retryAt = 0;
    quint64 generation = 0;
    std::optional<int> error{};
    bool live = false;
};

struct Selection {
    const Feed* feed = nullptr;
    const Element* element = nullptr;
};

bool prefer(const Selection& candidate, const Selection& previous)
{
    return !previous.element || candidate.element->epoch() > previous.element->epoch()
        || (candidate.element->epoch() == previous.element->epoch() && candidate.feed->cacheTime > previous.feed->cacheTime);
}

libsgp4::Eci positionAt(const libsgp4::SGP4& orbit, qint64 time)
{
    return orbit.FindPosition(libsgp4::DateTime(unixEpoch.Ticks() + time * 1000));
}

qint64 periodMs(const libsgp4::Tle& elements)
{
    return static_cast<qint64>(std::llround(std::clamp(day / elements.MeanMotion(),
                                                     double(second), double(predictionHorizon))));
}

struct ElevationSample {
    qint64 time = 0;
    double elevation = 0;
};

ElevationSample sampleElevation(const libsgp4::SGP4& orbit, libsgp4::Observer& observer, qint64 time)
{
    const auto look = observer.GetLookAngle(positionAt(orbit, time));
    const double elevation = libsgp4::Util::RadiansToDegrees(look.elevation);
    if (!std::isfinite(elevation))
        throw std::runtime_error("invalid elevation");
    return {time, elevation};
}

bool isLocalMaximum(const ElevationSample& left, const ElevationSample& middle, const ElevationSample& right)
{
    return middle.elevation >= std::max(left.elevation, right.elevation)
        && middle.elevation > std::min(left.elevation, right.elevation);
}

template<typename Sampler>
ElevationSample refinePeak(qint64 left, qint64 right, Sampler sample)
{
    while (right - left > 4) {
        const qint64 third = (right - left) / 3;
        if (sample(left + third).elevation < sample(right - third).elevation)
            left += third;
        else
            right -= third;
    }
    auto peak = sample(left);
    for (qint64 time = left + 1; time <= right; ++time) {
        const auto candidate = sample(time);
        if (candidate.elevation > peak.elevation)
            peak = candidate;
    }
    return peak;
}

bool visibleWithinHour(const libsgp4::Tle& elements, const Station& station, qint64 start)
{
    constexpr double minimum = 20;
    const auto end = start + 60 * minute;
    const auto step = std::clamp(periodMs(elements) / 180, 5 * second, 30 * second);
    const libsgp4::SGP4 orbit(elements);
    auto observer = station.observer();
    const auto sample = [&](qint64 time) { return sampleElevation(orbit, observer, time); };

    auto left = sample(start);
    if (left.elevation > minimum)
        return true;
    auto middle = sample(start + step);
    // Refine the edges too: a maximum just inside the window may lack an interior sample on each side.
    if (middle.elevation > minimum || refinePeak(left.time, middle.time, sample).elevation > minimum)
        return true;

    while (middle.time < end && !QThread::currentThread()->isInterruptionRequested()) {
        const auto right = sample(std::min(middle.time + step, end));
        if (right.elevation > minimum || (isLocalMaximum(left, middle, right)
                && refinePeak(left.time, right.time, sample).elevation > minimum))
            return true;
        if (right.time == end)
            return refinePeak(middle.time, right.time, sample).elevation > minimum;
        left = middle;
        middle = right;
    }
    return false;
}

bool usableLocation(const libsgp4::CoordGeodetic& location)
{
    return std::abs(location.latitude) <= libsgp4::kPI / 2 && std::isfinite(location.longitude)
        && std::isfinite(location.altitude);
}

QJsonArray groundTrack(const libsgp4::SGP4& orbit, const QJsonArray& current, qint64 now, qint64 duration, int direction)
{
    constexpr int samples = 60;
    QJsonArray track;
    track.append(current);
    // Sample outwards from the marker so a failed point only truncates that half of the track.
    for (int index = 1; index <= samples; ++index) {
        try {
            const auto location = positionAt(orbit, now + direction * (index * duration / samples)).ToGeodetic();
            if (!usableLocation(location))
                break;
            const auto latitude = libsgp4::Util::RadiansToDegrees(location.latitude);
            const auto longitude = libsgp4::Util::WrapNegPos180(libsgp4::Util::RadiansToDegrees(location.longitude));
            const QJsonArray point{latitude, longitude};
            if (direction < 0)
                track.prepend(point);
            else
                track.append(point);
        } catch (const std::exception&) {
            break;
        }
    }
    return track;
}

QJsonArray footprint(const libsgp4::CoordGeodetic& location, double longitude)
{
    constexpr double earthRadiusKm = 6371.0088;
    constexpr int samples = 120;
    const double angle = std::acos(earthRadiusKm / (earthRadiusKm + std::max(0.0, location.altitude)));
    const double centerSin = std::sin(location.latitude);
    const double centerCos = std::cos(location.latitude);
    const double angleSin = std::sin(angle);
    const double angleCos = std::cos(angle);

    QJsonArray points;
    double previousLongitude = longitude;
    for (int index = 0; index <= samples; ++index) {
        const double bearing = libsgp4::kTWOPI * index / samples;
        const double latitude = std::asin(std::clamp(centerSin * angleCos + centerCos * angleSin * std::cos(bearing),
                                                     -1.0, 1.0));
        const double offset = std::atan2(std::sin(bearing) * angleSin * centerCos,
                                         angleCos - centerSin * std::sin(latitude));
        previousLongitude += libsgp4::Util::WrapNegPos180(longitude + libsgp4::Util::RadiansToDegrees(offset)
                                                          - previousLongitude);
        points.append(QJsonArray{libsgp4::Util::RadiansToDegrees(latitude), previousLongitude});
    }

    // A footprint winding around a pole needs a cap along the top or bottom of the map.
    const double firstLongitude = points.first().toArray().at(1).toDouble();
    if (std::abs(previousLongitude - firstLongitude) > 180) {
        const double pole = location.latitude >= 0 ? 90 : -90;
        points.append(QJsonArray{pole, previousLongitude});
        points.append(QJsonArray{pole, firstLongitude});
    }
    return points;
}

QJsonObject satelliteMap(const libsgp4::Eci& position, const libsgp4::Tle& elements,
                         const std::optional<Station>& observer, qint64 now)
{
    const auto location = position.ToGeodetic();
    if (!usableLocation(location))
        return {};
    const auto latitude = libsgp4::Util::RadiansToDegrees(location.latitude);
    const auto longitude = libsgp4::Util::WrapNegPos180(libsgp4::Util::RadiansToDegrees(location.longitude));
    const QJsonArray marker{latitude, longitude};

    QJsonObject map{{"latitude", latitude}, {"longitude", longitude}, {"altitudeKm", location.altitude},
                    {"past", QJsonArray{}}, {"future", QJsonArray{}}, {"footprint", footprint(location, longitude)}};
    if (observer)
        map["observer"] = QJsonArray{observer->latitude, observer->longitude};
    try {
        // The deep-space propagator has mutable integration state. Keep live propagation independent.
        const libsgp4::SGP4 trackOrbit(elements);
        const auto halfPeriod = periodMs(elements) / 2;
        map["past"] = groundTrack(trackOrbit, marker, now, halfPeriod, -1);
        map["future"] = groundTrack(trackOrbit, marker, now, halfPeriod, 1);
    } catch (const std::exception&) {
        // The live marker and footprint remain available even if a separate track cannot be initialized.
    }
    return map;
}

class PassSearch {
public:
    PassSearch(const libsgp4::Tle& elements, const Station& station, qint64 now, double minimumElevation)
        : orbit_(elements), observer_(station.observer()), start_(now), minimum_(minimumElevation),
          period_(periodMs(elements)),
          step_(std::clamp(period_ / 120, second, minute)), lastSample_(now + predictionHorizon + period_ + step_)
    {
        const qint64 lookBack = sample(now).elevation >= minimum_ ? period_ : 0;
        left_ = sample(now - lookBack - 2 * step_);
        middle_ = sample(left_.time + step_);
    }

    bool advance()
    {
        // Yield between batches so the worker can still process UDP and HTTPS events.
        for (int count = 0; count < 128; ++count) {
            if (middle_.time + step_ > lastSample_ || QThread::currentThread()->isInterruptionRequested())
                return true;
            const auto right = sample(middle_.time + step_);
            if (isLocalMaximum(left_, middle_, right)) {
                const auto peak = refinePeak(left_.time, right.time, [this](qint64 time) { return sample(time); });
                if (peak.elevation > minimum_) {
                    const auto rise = crossing(peak, -1);
                    if (rise) {
                        const auto set = crossing(peak, 1);
                        if (set) {
                            const Pass pass{*rise, peak.time, *set, peak.elevation};
                            if (pass.rise <= start_ && start_ < pass.set)
                                active = pass;
                            if (start_ < pass.rise && pass.rise <= start_ + predictionHorizon) {
                                next = pass;
                                return true;
                            }
                        }
                    }
                }
            }
            left_ = middle_;
            middle_ = right;
        }
        return false;
    }

    std::optional<Pass> active;
    std::optional<Pass> next;

private:
    ElevationSample sample(qint64 time)
    {
        return sampleElevation(orbit_, observer_, time);
    }

    std::optional<qint64> crossing(const ElevationSample& peak, int direction)
    {
        qint64 inside = peak.time;
        for (qint64 offset = 0; offset < period_;) {
            if (QThread::currentThread()->isInterruptionRequested())
                return std::nullopt;
            offset = std::min(offset + step_, period_);
            const auto point = sample(peak.time + direction * offset);
            if (point.elevation > minimum_) {
                inside = point.time;
                continue;
            }
            qint64 outside = point.time;
            while (std::abs(inside - outside) > 1) {
                const auto middle = sample((inside + outside) / 2);
                if (middle.elevation > minimum_)
                    inside = middle.time;
                else
                    outside = middle.time;
            }
            return std::max(inside, outside);
        }
        return std::nullopt;
    }

    libsgp4::SGP4 orbit_;
    libsgp4::Observer observer_;
    const qint64 start_;
    const double minimum_;
    const qint64 period_;
    const qint64 step_;
    const qint64 lastSample_;
    ElevationSample left_;
    ElevationSample middle_;
};

struct UpcomingSearch {
    int request;
    qint64 start;
    Station station;
    std::vector<std::pair<int, libsgp4::Tle>> candidates{};
    std::size_t next = 0;
    QJsonArray visible{};
};

class Worker : public QObject {
public:
    Worker(quint16 guiPort, const QString& cacheDirectory)
        : guiPort_(guiPort), cacheDirectory_(cacheDirectory)
    {
        // Existing radio modules may bind their fixed ports only after a mode switch.
        for (int attempt = 0; attempt < 16; ++attempt) {
            if (!socket_.bind(QHostAddress::LocalHost, 0, QAbstractSocket::DontShareAddress)
                || !isReservedRadioPort(socket_.localPort()))
                break;
            socket_.close();
        }
        connect(&socket_, &QUdpSocket::readyRead, this, [this] { readCommands(); });
        connect(&tick_, &QTimer::timeout, this, [this] { tick(); });
        passTimer_.setSingleShot(true);
        connect(&passTimer_, &QTimer::timeout, this, [this] { advancePass(); });
        upcomingTimer_.setSingleShot(true);
        connect(&upcomingTimer_, &QTimer::timeout, this, [this] { advanceUpcoming(); });
    }

    ~Worker() override
    {
        for (auto& feed : feeds_) {
            if (feed.reply) {
                disconnect(feed.reply, nullptr, this, nullptr);
                feed.reply->abort();
            }
        }
    }

    quint16 controlPort() const { return socket_.localPort(); }

    void initialize()
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        checkFeeds(now);
        nextCatalog_ = now + minute;
        sendCatalog(now);
        sendState(now);
        tick_.start(second);
    }

private:
    void readCommands()
    {
        while (socket_.hasPendingDatagrams() && !QThread::currentThread()->isInterruptionRequested()) {
            const bool oversized = socket_.pendingDatagramSize() > maxDatagramBytes;
            const auto packet = socket_.receiveDatagram(maxDatagramBytes);
            if (oversized || packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != guiPort_)
                continue;
            const auto message = QJsonDocument::fromJson(packet.data()).object();
            if (!message.value("v").isDouble() || message.value("v").toDouble() != 1)
                continue;
            const QString type = message.value("type").toString();
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (type == QStringLiteral("upcoming")) {
                beginUpcoming(message, now);
                continue;
            } else if (type == QStringLiteral("configure")) {
                if (!configure(message, now))
                    continue;
            } else if (type != QStringLiteral("query")) {
                continue;
            }
            sendCatalog(now);
            sendState(now);
        }
    }

    bool configure(const QJsonObject& message, qint64 now)
    {
        const auto id = message.value("id").toInt(-1);
        const auto minimum = message.value("minimumElevation").toDouble(-1);
        if (id < 1 || id > 999999999 || minimum < 0 || minimum > 90)
            return false;
        const auto coordinates = message.value("observer");
        const auto station = parseStation(coordinates);
        if (!coordinates.isNull() && !station)
            return false;

        if (id == selectedId_ && station == station_ && minimum == minimumElevation_)
            return true;
        selectedId_ = id;
        station_ = station;
        minimumElevation_ = minimum;
        rebuildOrbit(findElement(selectedId_, now));
        return true;
    }

    void beginUpcoming(const QJsonObject& message, qint64 now)
    {
        const int request = message.value("request").toInt();
        const auto ids = message.value("ids");
        const auto station = parseStation(message.value("observer"));
        if (request <= 0 || !ids.isArray() || !station)
            return;

        // Freeze the location, time window and element choice while the scan yields to the rest of the worker.
        UpcomingSearch search{request, now, *station};
        QSet<int> seen;
        const auto requested = ids.toArray();
        for (const auto& value : requested) {
            const int id = value.toInt();
            if (id < 1 || id > 999999999 || seen.contains(id))
                continue;
            seen.insert(id);
            const auto selected = findElement(id, now);
            if (selected.element)
                search.candidates.emplace_back(id, selected.element->tle);
        }
        upcoming_ = std::move(search);
        upcomingTimer_.start(1);
    }

    void advanceUpcoming()
    {
        if (!upcoming_)
            return;
        auto& search = *upcoming_;
        QElapsedTimer batch;
        batch.start();
        for (int count = 0; count < 12 && search.next < search.candidates.size(); ++count) {
            if (QThread::currentThread()->isInterruptionRequested())
                return;
            const auto& [id, elements] = search.candidates[search.next++];
            try {
                if (visibleWithinHour(elements, search.station, search.start))
                    search.visible.append(id);
            } catch (const std::exception&) {
                // A satellite with unpropagatable elements cannot match this window.
            }
            if (batch.elapsed() >= 4)
                break;
        }
        if (search.next < search.candidates.size()) {
            upcomingTimer_.start(1);
            return;
        }
        send({{"v", 1}, {"type", "upcoming"}, {"request", search.request}, {"ids", search.visible}});
        upcoming_.reset();
    }

    void tick()
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now >= nextCatalog_) {
            checkFeeds(now);
            sendCatalog(now);
            nextCatalog_ = now + minute;
        }
        sendState(now);
    }

    void send(const QJsonObject& object)
    {
        socket_.writeDatagram(QJsonDocument(object).toJson(QJsonDocument::Compact), QHostAddress::LocalHost, guiPort_);
    }

    void sendCatalog(qint64 now)
    {
        // Keep the default selections in the dropdown while distinguishing them from usable entries.
        QJsonArray satellites{
            QJsonObject{{"id", issId}, {"name", QStringLiteral("ISS")},
                        {"available", findElement(issId, now).element != nullptr}},
            QJsonObject{{"id", qo100Id}, {"name", QStringLiteral("QO-100")},
                        {"available", findElement(qo100Id, now).element != nullptr}}
        };
        int bytes = 180;
        std::map<int, Selection> catalog;
        for (const auto& feed : feeds_) {
            for (const auto& [id, element] : feed.elements) {
                if (id == issId || id == qo100Id || !usableEpoch(element.epochMs, now))
                    continue;
                const Selection candidate{&feed, &element};
                auto& entry = catalog[id];
                if (prefer(candidate, entry))
                    entry = candidate;
            }
        }
        for (const auto& [id, entry] : catalog) {
            QString name = QString::fromStdString(entry.element->tle.Name()).simplified().left(80);
            if (name.isEmpty())
                name = QString::number(id);
            const QJsonObject item{{"id", id}, {"name", name}};
            bytes += QJsonDocument(item).toJson(QJsonDocument::Compact).size() + 1;
            if (bytes > maxDatagramBytes)
                break;
            satellites.append(item);
        }
        send({{"v", 1}, {"type", "catalog"}, {"satellites", satellites}});
    }

    Selection findElement(int id, qint64 now) const
    {
        Selection best;
        for (const auto& feed : feeds_) {
            const auto entry = feed.elements.find(id);
            if (entry == feed.elements.end() || !usableEpoch(entry->second.epochMs, now))
                continue;
            const Selection candidate{&feed, &entry->second};
            if (prefer(candidate, best))
                best = candidate;
        }
        return best;
    }

    bool hasUsableElements(qint64 now) const
    {
        return std::any_of(feeds_.cbegin(), feeds_.cend(), [now](const Feed& feed) {
            return std::any_of(feed.elements.cbegin(), feed.elements.cend(), [now](const auto& entry) {
                return usableEpoch(entry.second.epochMs, now);
            });
        });
    }

    void sendState(qint64 now)
    {
        QJsonObject state{{"v", 1}, {"type", "state"}, {"id", selectedId_}, {"time", isoUtc(now)},
                          {"epoch", QJsonValue::Null}, {"status", "unavailable"}, {"passState", "waiting"},
                          {"active", QJsonValue::Null}, {"next", QJsonValue::Null}};
        QJsonObject feedErrors;
        bool refreshing = false;
        for (const auto& feed : feeds_) {
            refreshing |= feed.reply != nullptr;
            if (feed.error)
                feedErrors[QString::fromLatin1(feed.name)] = *feed.error;
        }
        state["refreshing"] = refreshing;
        if (!feedErrors.isEmpty())
            state["feedErrors"] = feedErrors;

        const auto selected = findElement(selectedId_, now);
        if (selected.element) {
            state["epoch"] = isoUtc(selected.element->epochMs);
            state["source"] = QString::fromLatin1(selected.feed->name);
        }
        if (orbitFeed_ != selected.feed || (selected.feed && orbitGeneration_ != selected.feed->generation))
            rebuildOrbit(selected);

        std::optional<libsgp4::Eci> position;
        if (selected.element && orbit_) {
            try {
                position.emplace(positionAt(*orbit_, now));
                const auto map = satelliteMap(*position, selected.element->tle, station_, now);
                if (!map.isEmpty())
                    state["map"] = map;
            } catch (const std::exception&) {
                // A failed map calculation does not invalidate a successfully propagated live position.
            }
        }
        if (!station_) {
            state["status"] = "no-observer";
        } else if (!selected.element) {
            if (refreshing)
                state["status"] = "loading";
            else if (hasUsableElements(now))
                state["status"] = "no-elements";
        } else if (!position || !observer_) {
            state["status"] = "error";
        } else {
            try {
                const auto look = observer_->GetLookAngle(*position);
                if (!std::isfinite(look.azimuth) || !std::isfinite(look.elevation) || !std::isfinite(look.range)
                    || !std::isfinite(look.rangeRate))
                    throw std::runtime_error("invalid satellite state");
                const bool cached = !selected.feed->live || now - selected.feed->cacheTime >= selected.feed->interval
                    || now - selected.element->epochMs >= staleElementAge;
                state["status"] = cached ? "cached" : "ready";
                state["azimuth"] = libsgp4::Util::RadiansToDegrees(look.azimuth);
                state["elevation"] = libsgp4::Util::RadiansToDegrees(look.elevation);
                state["rangeKm"] = look.range;
                state["rangeRateKmS"] = look.rangeRate;
                addPassState(state, selected.element->tle, now);
            } catch (const std::exception&) {
                state["status"] = "error";
            }
        }
        send(state);
    }

    void rebuildOrbit(const Selection& selected)
    {
        orbit_.reset();
        observer_.reset();
        passSearch_.reset();
        passTimer_.stop();
        havePassResult_ = false;
        active_.reset();
        next_.reset();
        predictAfter_ = 0;
        orbitFeed_ = selected.feed;
        orbitGeneration_ = selected.feed ? selected.feed->generation : 0;
        if (selected.element) {
            try {
                orbit_.emplace(selected.element->tle);
                if (station_)
                    observer_ = station_->observer();
            } catch (const std::exception&) {
                // The selected elements cannot be propagated.
            }
        }
    }

    void addPassState(QJsonObject& state, const libsgp4::Tle& elements, qint64 now)
    {
        if (!passSearch_ && now >= predictAfter_) {
            predictAfter_ = now + 5 * minute;
            try {
                passSearch_.emplace(elements, *station_, now, minimumElevation_);
                passTimer_.start(1);
            } catch (const std::exception&) {
                havePassResult_ = false;
            }
        }
        if (!havePassResult_)
            return;

        const auto ongoing = [now](const std::optional<Pass>& pass) {
            return pass && pass->rise <= now && now < pass->set;
        };
        const auto active = ongoing(active_) ? active_ : ongoing(next_) ? next_ : std::nullopt;
        const auto next = next_ && now < next_->rise ? next_ : std::nullopt;
        if (active || next) {
            state["passState"] = "bounded";
            state["active"] = passJson(active);
            state["next"] = passJson(next);
        } else {
            state["passState"] = state.value("elevation").toDouble() > minimumElevation_ ? "continuous" : "none";
        }
    }

    void advancePass()
    {
        if (!passSearch_)
            return;
        try {
            if (!passSearch_->advance()) {
                passTimer_.start(1);
                return;
            }
            active_ = passSearch_->active;
            next_ = passSearch_->next;
            havePassResult_ = true;
            if (active_)
                predictAfter_ = std::min(predictAfter_, active_->set);
            if (next_)
                predictAfter_ = std::min(predictAfter_, next_->rise);
        } catch (const std::exception&) {
            havePassResult_ = false;
        }
        passSearch_.reset();
    }

    QString cachePath(const Feed& feed) const
    {
        return QDir(cacheDirectory_).filePath(QString::fromLatin1(feed.cacheFile));
    }

    QString attemptPath(const Feed& feed) const
    {
        return QDir(cacheDirectory_).filePath(QString::fromLatin1(feed.name) + QStringLiteral("-attempt"));
    }

    void loadCache(Feed& feed, qint64 now)
    {
        if (cacheDirectory_.isEmpty())
            return;
        QFile file(cachePath(feed));
        const QFileInfo info(file);
        const auto modified = info.lastModified().toMSecsSinceEpoch();
        if (modified <= feed.cacheTime || modified > now + day || info.size() > maxFeedBytes
            || !file.open(QIODevice::ReadOnly))
            return;
        const auto data = file.read(maxFeedBytes + 1);
        auto snapshot = data.size() <= maxFeedBytes ? feed.parse(data, now) : ElementMap{};
        if (snapshot.empty())
            return;
        feed.elements = std::move(snapshot);
        ++feed.generation;
        feed.cacheTime = modified;
        feed.live = false;
        if (modified > feed.lastAttempt) {
            feed.error.reset();
            feed.retryAt = 0;
        }
    }

    void loadAttempt(Feed& feed, qint64 now)
    {
        if (cacheDirectory_.isEmpty())
            return;
        QFile previous(attemptPath(feed));
        if (!previous.open(QIODevice::ReadOnly))
            return;
        const auto fields = previous.read(80).trimmed().split(' ');
        if (fields.size() != 2 && fields.size() != 3)
            return;
        bool valid = false;
        const qint64 attempted = fields.front().toLongLong(&valid);
        if (!valid || attempted < feed.lastAttempt || attempted > now + day)
            return;
        feed.lastAttempt = attempted;
        const int error = fields[1].toInt(&valid);
        // The original CelesTrak cache used 0 for no error and never recorded transport failures.
        if (attempted >= feed.cacheTime && valid && (error != 0 || fields.size() == 3) && error >= 0)
            feed.error = error;
        else
            feed.error.reset();
        const qint64 retryAt = fields.size() == 3 ? fields[2].toLongLong() : 0;
        feed.retryAt = attempted >= feed.cacheTime && retryAt <= now + 7 * day ? retryAt : 0;
    }

    bool due(const Feed& feed, qint64 now) const
    {
        if (now < feed.retryAt || now - std::max(feed.lastAttempt, feed.cacheTime) < feed.interval)
            return false;
        const int error = feed.error.value_or(0);
        const bool denied = (error >= 300 && error < 400) || error == 401 || error == 403 || error == 404 || error == 410;
        return !(feed.pauseOnDenial && denied);
    }

    bool reserveDownload(Feed& feed, qint64 now)
    {
        if (!due(feed, now))
            return false;
        if (!cacheDirectory_.isEmpty() && QDir().mkpath(cacheDirectory_)) {
            QLockFile lock(attemptPath(feed) + QStringLiteral(".lock"));
            if (!lock.tryLock(0))
                return false;
            loadCache(feed, now);
            loadAttempt(feed, now);
            if (!due(feed, now))
                return false;
            feed.lastAttempt = now;
            feed.retryAt = 0;
            storeAttempt(feed);
        } else {
            feed.lastAttempt = now;
            feed.retryAt = 0;
        }
        return true;
    }

    void storeAttempt(const Feed& feed) const
    {
        if (cacheDirectory_.isEmpty())
            return;
        QSaveFile file(attemptPath(feed));
        const QByteArray value = QByteArray::number(feed.lastAttempt) + ' ' + QByteArray::number(feed.error.value_or(-1))
            + ' ' + QByteArray::number(feed.retryAt) + '\n';
        if (file.open(QIODevice::WriteOnly) && file.write(value) == value.size())
            file.commit();
    }

    void checkFeeds(qint64 now)
    {
        for (auto& feed : feeds_) {
            loadCache(feed, now);
            loadAttempt(feed, now);
            maybeRefresh(feed, now);
        }
    }

    void maybeRefresh(Feed& feed, qint64 now)
    {
        if (feed.reply || QThread::currentThread()->isInterruptionRequested() || !reserveDownload(feed, now))
            return;
        QNetworkRequest request{QUrl(QString::fromLatin1(feed.url))};
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setRawHeader("User-Agent", "KMdigi-SatTracker/1.0 (+https://github.com/dj0abr/KMdigi)");
        request.setRawHeader("Accept", feed.mediaType);
        auto* const reply = network_.get(request);
        feed.reply = reply;
        reply->setReadBufferSize(64 * 1024);
        feed.data.clear();
        connect(reply, &QNetworkReply::readyRead, this, [&feed, reply] {
            feed.data += reply->readAll();
            if (feed.data.size() > maxFeedBytes)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, &feed] { finishDownload(feed); });
        QTimer::singleShot(10000, reply, [reply] {
            if (reply->isRunning())
                reply->abort();
        });
    }

    static qint64 retryAfterTime(const QByteArray& header, qint64 now)
    {
        bool valid = false;
        const qint64 seconds = header.toLongLong(&valid);
        if (valid && seconds >= 0)
            return now + std::min(seconds, 7 * day / second) * second;
        const auto date = QDateTime::fromString(QString::fromLatin1(header), Qt::RFC2822Date);
        return date.isValid() ? std::min(date.toMSecsSinceEpoch(), now + 7 * day) : 0;
    }

    void finishDownload(Feed& feed)
    {
        auto* const completed = std::exchange(feed.reply, nullptr);
        completed->deleteLater();
        const int statusCode = completed->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        ElementMap snapshot;
        if (completed->error() == QNetworkReply::NoError && statusCode == 200) {
            feed.data += completed->readAll();
            if (feed.data.size() <= maxFeedBytes)
                snapshot = feed.parse(feed.data, now);
        }
        if (snapshot.empty()) {
            feed.live = false;
            feed.error = statusCode != 200 ? statusCode : 0;
            feed.retryAt = retryAfterTime(completed->rawHeader("Retry-After"), now);
            if (*feed.error != 0)
                qWarning("KMdigi satellite data request for %s returned HTTP %d", feed.name, *feed.error);
        } else {
            feed.elements = std::move(snapshot);
            ++feed.generation;
            feed.cacheTime = now;
            feed.live = true;
            feed.error.reset();
            feed.retryAt = 0;
            if (!cacheDirectory_.isEmpty()) {
                const auto path = cachePath(feed);
                QSaveFile file(path);
                if (file.open(QIODevice::WriteOnly) && file.write(feed.data) == feed.data.size() && file.commit())
                    feed.cacheTime = QFileInfo(path).lastModified().toMSecsSinceEpoch();
            }
        }
        storeAttempt(feed);
        feed.data.clear();
        sendCatalog(now);
        sendState(now);
    }

    const quint16 guiPort_;
    const QString cacheDirectory_;
    QUdpSocket socket_;
    QTimer tick_;
    QTimer passTimer_;
    QTimer upcomingTimer_;
    QNetworkAccessManager network_;
    std::array<Feed, 2> feeds_{{
        {"celestrak", "https://celestrak.org/NORAD/elements/gp.php?GROUP=amateur&FORMAT=CSV",
         "celestrak.csv", "text/csv", 6 * 60 * minute, parseCelesTrak, true},
        {"amsat", "https://orbdata.amsat.org/gpdata/AMSAT-GeneralPerturbations.json",
         "amsat.json", "application/json", day, parseAmsat, false},
    }};
    qint64 nextCatalog_ = 0;
    int selectedId_ = issId;
    std::optional<Station> station_;
    double minimumElevation_ = 0;
    const Feed* orbitFeed_ = nullptr;
    quint64 orbitGeneration_ = 0;
    std::optional<libsgp4::SGP4> orbit_;
    std::optional<libsgp4::Observer> observer_;
    std::optional<PassSearch> passSearch_;
    std::optional<UpcomingSearch> upcoming_;
    std::optional<Pass> active_;
    std::optional<Pass> next_;
    qint64 predictAfter_ = 0;
    bool havePassResult_ = false;
};

QString defaultCacheDirectory()
{
    const auto base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return base.isEmpty() ? QString{} : QDir(base).filePath(QStringLiteral("sattracker"));
}

} // namespace

class SatTracker::Thread : public QThread {
public:
    Thread(quint16 guiPort, const QString& cacheDirectory)
        : guiPort_(guiPort), cacheDirectory_(cacheDirectory)
    {
    }

    quint16 startAndBind()
    {
        auto port = bound_.get_future();
        start();
        return port.get();
    }

private:
    void run() override
    {
        Worker worker(guiPort_, cacheDirectory_);
        bound_.set_value(worker.controlPort());
        if (worker.controlPort() == 0 || isInterruptionRequested())
            return;
        worker.initialize();
        if (!isInterruptionRequested())
            exec();
    }

    const quint16 guiPort_;
    const QString cacheDirectory_;
    std::promise<quint16> bound_;
};

SatTracker::SatTracker(quint16 guiPort, const QString& cacheDirectory)
    : thread_(std::make_unique<Thread>(guiPort, cacheDirectory.isEmpty() ? defaultCacheDirectory() : cacheDirectory)),
      controlPort_(thread_->startAndBind())
{
}

SatTracker::~SatTracker()
{
    thread_->requestInterruption();
    thread_->quit();
    thread_->wait();
}

quint16 SatTracker::controlPort() const
{
    return controlPort_;
}

} // namespace kmdigi
