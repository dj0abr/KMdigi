#include "sat_map_page.hpp"
#include "language.hpp"
#include "settings.hpp"

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

static void initSatMapResources()
{
    static const auto initialized = [] {
        Q_INIT_RESOURCE(sat_map);
        return true;
    }();
    Q_UNUSED(initialized);
}

namespace kmdigi {
namespace {

const QRectF world(-180.0, -90.0, 360.0, 180.0);
constexpr double maxZoom = 128.0;
const auto vectorLayer = QStringLiteral("vector");
const auto satelliteLayer = QStringLiteral("satellite");
const QColor water(9, 25, 37);
const QColor land(24, 51, 68);
const QColor border(52, 83, 102);
const QColor grid(32, 60, 77);
const QColor equator(53, 82, 97);
const QColor trackColor(91, 232, 205);
const QColor observerColor(253, 195, 115);
const QColor labelBackground(8, 22, 33, 225);

QPainterPath readMapPath(const QString& path)
{
    // SatOrbit's Natural Earth paths use absolute move, line and close commands.
    static const QRegularExpression command(QStringLiteral(
        "([ML])(-?[0-9]+(?:\\.[0-9]+)?),(-?[0-9]+(?:\\.[0-9]+)?)|Z"));
    QPainterPath result;
    result.setFillRule(Qt::WindingFill);
    auto matches = command.globalMatch(path);
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (match.captured(0) == QLatin1String("Z")) {
            result.closeSubpath();
        } else {
            const QPointF point(match.captured(2).toDouble(), match.captured(3).toDouble());
            if (match.captured(1) == QLatin1String("M")) {
                result.moveTo(point);
            } else {
                result.lineTo(point);
            }
        }
    }
    return result;
}

struct Basemap {
    QPainterPath land;
    QPainterPath borders;
};

const Basemap& basemap()
{
    static const auto data = [] {
        QFile file(QStringLiteral(":/sattracker/world-map.json"));
        if (!file.open(QIODevice::ReadOnly)) {
            return Basemap{};
        }
        const auto object = QJsonDocument::fromJson(file.readAll()).object();
        return Basemap{readMapPath(object.value(QStringLiteral("land")).toString()),
                       readMapPath(object.value(QStringLiteral("borders")).toString())};
    }();
    return data;
}

std::optional<QPointF> mapPoint(const QJsonValue& latitude, const QJsonValue& longitude,
                               double longitudeLimit = 180.0)
{
    const double lat = latitude.toDouble(1000);
    const double lon = longitude.toDouble(1000);
    if (!std::isfinite(lat) || !std::isfinite(lon) || std::abs(lat) > 90.0 || std::abs(lon) > longitudeLimit) {
        return std::nullopt;
    }
    return QPointF(lon, -lat);
}

std::optional<QPointF> mapPoint(const QJsonValue& coordinates, double longitudeLimit = 180.0)
{
    const auto point = coordinates.toArray();
    return point.size() == 2 ? mapPoint(point.at(0), point.at(1), longitudeLimit) : std::nullopt;
}

QPainterPath groundTrack(const QJsonArray& samples)
{
    QPainterPath path;
    std::optional<QPointF> previous;
    for (const auto& sample : samples) {
        const auto point = mapPoint(sample);
        if (!point) {
            previous.reset();
            continue;
        }
        if (!previous) {
            path.moveTo(*point);
        } else if (std::abs(point->x() - previous->x()) > 180.0) {
            // End the segment at the edge and continue at the matching point on the other side.
            const double edge = point->x() < previous->x() ? 180.0 : -180.0;
            const double step = point->x() + 2.0 * edge - previous->x();
            const auto latitude = qFuzzyIsNull(step) ? point->y() :
                previous->y() + (point->y() - previous->y()) * (edge - previous->x()) / step;
            path.lineTo(edge, latitude);
            path.moveTo(-edge, latitude);
            path.lineTo(*point);
        } else {
            path.lineTo(*point);
        }
        previous = point;
    }
    return path;
}

QPen mapPen(const QColor& color, double width, Qt::PenStyle style = Qt::SolidLine)
{
    QPen pen(color, width, style, Qt::RoundCap, Qt::RoundJoin);
    pen.setCosmetic(true);
    return pen;
}

void paintBasemap(QPainter& painter, const QImage& image)
{
    if (image.isNull()) {
        const auto& base = basemap();
        painter.fillPath(base.land, land);
        painter.strokePath(base.borders, mapPen(border, 0.65));
    } else {
        painter.drawImage(world, image);
        painter.fillRect(world, QColor(6, 16, 30, 82));
    }
    painter.setPen(mapPen(image.isNull() ? grid : QColor(230, 245, 255, 54), 0.65));
    for (int longitude = -150; longitude <= 150; longitude += 30) {
        painter.drawLine(QPointF(longitude, -90), QPointF(longitude, 90));
    }
    for (int latitude : {-60, -30, 30, 60}) {
        painter.drawLine(QPointF(-180, latitude), QPointF(180, latitude));
    }
    painter.setPen(mapPen(image.isNull() ? equator : QColor(230, 245, 255, 92), 0.9));
    painter.drawLine(QPointF(-180, 0), QPointF(180, 0));
}

void paintMarker(QPainter& painter, const QRectF& view, const QPointF& point, const QString& name,
                 const QColor& color, bool satellite)
{
    if (!view.contains(point)) {
        return;
    }
    const double radius = satellite ? 5.2 : 3.8;
    painter.setPen(QPen(QColor(7, 18, 27), 2.3));
    painter.setBrush(color);
    painter.drawEllipse(point, radius, radius);
    if (name.isEmpty() || view.width() < 60) {
        return;
    }

    const auto metrics = painter.fontMetrics();
    const auto text = metrics.elidedText(name, Qt::ElideRight, qRound(std::min(view.width() - 24, 210.0)));
    const double labelWidth = metrics.horizontalAdvance(text) + 13.0;
    const double labelHeight = metrics.height() + 5.0;
    const double x = point.x() + labelWidth + 18.0 < view.right()
        ? point.x() + 10.0 : std::max(view.left() + 3.0, point.x() - labelWidth - 10.0);
    const double y = std::clamp(point.y() - labelHeight / 2.0, view.top(),
                                std::max(view.top(), view.bottom() - labelHeight));
    const QRectF label(x, y, labelWidth, labelHeight);
    painter.setPen(Qt::NoPen);
    painter.setBrush(labelBackground);
    painter.drawRoundedRect(label, 4, 4);
    painter.setPen(QColor(239, 251, 255));
    painter.drawText(label, Qt::AlignCenter, text);
}

QPointF mousePosition(const QMouseEvent& event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event.position();
#else
    return event.localPos();
#endif
}

} // namespace

SatMapPage::SatMapPage(QSettings& settings, QWidget* parent)
    : QWidget(parent), view_(new QWidget), status_(new QLabel), layer_(new QComboBox),
      zoomIn_(new QPushButton(QStringLiteral("+"))), zoomOut_(new QPushButton(QStringLiteral("−"))),
      reset_(new QPushButton(QStringLiteral("↺")))
{
    initSatMapResources();
    setObjectName(QStringLiteral("satMapPage"));
    setFocusPolicy(Qt::StrongFocus);
    view_->setObjectName(QStringLiteral("satMapCanvas"));
    view_->setAttribute(Qt::WA_TransparentForMouseEvents);
    status_->setObjectName(QStringLiteral("satMapStatus"));
    status_->setTextFormat(Qt::PlainText);
    status_->setAlignment(Qt::AlignCenter);
    status_->setStyleSheet(QStringLiteral(
        "QLabel { background: rgba(8, 22, 33, 225); color: #b6ccdc; border-radius: 4px; padding: 5px 9px; }"));
    layer_->setObjectName(QStringLiteral("satMapLayer"));
    layer_->addItem(QString(), vectorLayer);
    layer_->addItem(QString(), satelliteLayer);
    layer_->setItemData(0, QStringLiteral("Natural Earth · World Atlas"), Qt::ToolTipRole);
    layer_->setItemData(1, QStringLiteral("NASA Earth Observatory · Reto Stöckli"), Qt::ToolTipRole);
    zoomIn_->setObjectName(QStringLiteral("satMapZoomIn"));
    zoomOut_->setObjectName(QStringLiteral("satMapZoomOut"));
    reset_->setObjectName(QStringLiteral("satMapReset"));
    for (auto* control : {zoomOut_, zoomIn_, reset_}) {
        control->setFixedWidth(40);
    }

    auto* layout = new QVBoxLayout(this);
    auto* toolbar = new QHBoxLayout;
    auto* locationHint = new QLabel;
    locationHint->setObjectName(QStringLiteral("satMapLocationHint"));
    toolbar->addWidget(layer_);
    toolbar->addStretch();
    toolbar->addWidget(locationHint);
    toolbar->addStretch();
    toolbar->addWidget(zoomOut_);
    toolbar->addWidget(zoomIn_);
    toolbar->addWidget(reset_);
    layout->addLayout(toolbar);
    layout->addWidget(view_, 1);
    auto* overlay = new QVBoxLayout(view_);
    overlay->addStretch();
    overlay->addWidget(status_, 0, Qt::AlignHCenter);

    const int vectorIndex = layer_->findData(vectorLayer);
    connect(layer_, qOverload<int>(&QComboBox::currentIndexChanged), &settings, [this, &settings, vectorIndex](int index) {
        if (index < 0) {
            return;
        }
        const auto layer = layer_->itemData(index).toString();
        if (layer == satelliteLayer && earthImage_.isNull()
            && !earthImage_.load(QStringLiteral(":/sattracker/earth-satellite.jpg"))) {
            layer_->setCurrentIndex(vectorIndex);
            return;
        }
        settings.setValue(settings::satMapLayer, layer);
        update();
    });
    const auto savedLayer = settings.value(settings::satMapLayer, vectorLayer).toString();
    const int savedIndex = layer_->findData(savedLayer);
    layer_->setCurrentIndex(savedIndex >= 0 ? savedIndex : vectorIndex);
    connect(zoomOut_, &QPushButton::clicked, this, [this] { setZoom(zoom_ / 1.5); });
    connect(zoomIn_, &QPushButton::clicked, this, [this] { setZoom(zoom_ * 1.5); });
    connect(reset_, &QPushButton::clicked, this, [this] { setZoom(1.0); });
    setZoom(1.0);

    retranslateOnLanguageChange(this, [this, locationHint] {
        setAccessibleName(tr("Weltkarte"));
        layer_->setItemText(0, tr("Vektorkarte"));
        layer_->setItemText(1, tr("Satellitenbild"));
        locationHint->setText(tr("Standort per Doppelklick setzen"));
        zoomIn_->setToolTip(tr("Vergrößern"));
        zoomIn_->setAccessibleName(zoomIn_->toolTip());
        zoomOut_->setToolTip(tr("Verkleinern"));
        zoomOut_->setAccessibleName(zoomOut_->toolTip());
        reset_->setToolTip(tr("Ansicht zurücksetzen"));
        reset_->setAccessibleName(reset_->toolTip());
        updateStatus();
        update();
    });
}

void SatMapPage::setSatellite(const QString& name, const QJsonObject& map)
{
    satelliteName_ = name;
    setAccessibleDescription(name);
    satellite_ = mapPoint(map.value(QStringLiteral("latitude")), map.value(QStringLiteral("longitude")));
    observer_ = mapPoint(map.value(QStringLiteral("observer")));
    past_ = groundTrack(map.value(QStringLiteral("past")).toArray());
    future_ = groundTrack(map.value(QStringLiteral("future")).toArray());
    footprint_ = QPainterPath();
    outline_ = QPainterPath();
    const auto footprint = map.value(QStringLiteral("footprint")).toArray();
    QPolygonF points;
    for (const auto& sample : footprint) {
        const auto point = mapPoint(sample, 720.0);
        if (!point) {
            points.clear();
            break;
        }
        points.append(*point);
    }
    if (points.size() >= 3) {
        footprint_.addPolygon(points);
        footprint_.closeSubpath();
        // Vertices on the map edge close a polar fill and are not part of its horizon.
        const bool polarCap = std::abs(points.back().y()) == 90.0 &&
            points.at(points.size() - 2).y() == points.back().y();
        if (polarCap) {
            points.resize(points.size() - 2);
        }
        outline_.addPolygon(points);
        if (!polarCap) {
            outline_.closeSubpath();
        }
    }
    updateStatus();
    update();
}

QRectF SatMapPage::mapRect() const
{
    return view_->geometry();
}

double SatMapPage::scale() const
{
    const auto view = mapRect();
    return std::max(0.01, std::min(view.width() / world.width(), view.height() / world.height())) * zoom_;
}

QPointF SatMapPage::boundedCenter(double pixelsPerDegree) const
{
    const double latitudeLimit = std::max(0.0, 90.0 - mapRect().height() / (2.0 * pixelsPerDegree));
    return {std::remainder(center_.x(), world.width()), std::clamp(center_.y(), -latitudeLimit, latitudeLimit)};
}

QPointF SatMapPage::mapOrigin(double pixelsPerDegree) const
{
    return mapRect().center() - boundedCenter(pixelsPerDegree) * pixelsPerDegree;
}

void SatMapPage::setZoom(double value, std::optional<QPointF> anchor)
{
    const double oldScale = scale();
    center_ = boundedCenter(oldScale);
    zoom_ = std::clamp(value, 1.0, maxZoom);
    const double newScale = scale();
    if (zoom_ == 1.0) {
        center_ = {};
        finishPan();
    } else if (anchor) {
        center_ += (*anchor - mapRect().center()) * (1.0 / oldScale - 1.0 / newScale);
    }
    center_ = boundedCenter(newScale);
    zoomIn_->setEnabled(zoom_ < maxZoom);
    zoomOut_->setEnabled(zoom_ > 1.0);
    reset_->setEnabled(zoom_ > 1.0);
    update();
}

void SatMapPage::panBy(QPointF pixels)
{
    const double pixelsPerDegree = scale();
    center_ = boundedCenter(pixelsPerDegree) - pixels / pixelsPerDegree;
    center_ = boundedCenter(pixelsPerDegree);
    update();
}

void SatMapPage::finishPan()
{
    dragPosition_.reset();
    panning_ = false;
    unsetCursor();
}

void SatMapPage::updateStatus()
{
    const auto message = tr("Keine Bahndaten für die Karte");
    const auto name = status_->fontMetrics().elidedText(satelliteName_, Qt::ElideRight, 210);
    status_->setText(name.isEmpty() ? message : QStringLiteral("%1 · %2").arg(name, message));
    status_->setVisible(!satellite_);
}

void SatMapPage::paintEvent(QPaintEvent*)
{
    const auto view = mapRect();
    const double pixelsPerDegree = scale();
    const auto origin = mapOrigin(pixelsPerDegree);
    const int firstTile = zoom_ == 1.0 ? 0 :
        int(std::floor(((view.left() - origin.x()) / pixelsPerDegree + 180.0) / world.width()));
    const int lastTile = zoom_ == 1.0 ? 0 :
        int(std::floor(((view.right() - origin.x()) / pixelsPerDegree + 180.0) / world.width()));
    const bool photo = layer_->currentData().toString() == satelliteLayer && !earthImage_.isNull();

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.fillRect(view, water);
    painter.setClipRect(view);
    painter.save();
    painter.translate(origin);
    painter.scale(pixelsPerDegree, pixelsPerDegree);
    const QRectF footprintBounds = footprint_.boundingRect();
    for (int tile = firstTile; tile <= lastTile; ++tile) {
        painter.save();
        painter.translate(tile * world.width(), 0);
        painter.setClipRect(world, Qt::IntersectClip);
        paintBasemap(painter, photo ? earthImage_ : QImage{});
        if (satellite_) {
            if (!footprint_.isEmpty()) {
                const int start = int(std::ceil((world.left() - footprintBounds.right()) / world.width()));
                const int end = int(std::floor((world.right() - footprintBounds.left()) / world.width()));
                for (int copy = start; copy <= end; ++copy) {
                    const double offset = copy * world.width();
                    painter.fillPath(footprint_.translated(offset, 0), QColor(91, 232, 205, 36));
                    painter.strokePath(outline_.translated(offset, 0), mapPen(QColor(91, 232, 205, 190), 1.3));
                }
            }
            painter.strokePath(past_, mapPen(trackColor, 1.6, Qt::DashLine));
            painter.strokePath(future_, mapPen(trackColor, 1.6));
        }
        painter.restore();
    }
    painter.restore();

    if (zoom_ == 1.0 && view.width() >= 480) {
        const QColor degreeColor = photo ? QColor(207, 225, 236) : QColor(154, 179, 197);
        painter.setPen(degreeColor);
        const double y = std::min(origin.y() + world.bottom() * pixelsPerDegree - 5, view.bottom() - 24);
        for (int longitude = -150; longitude <= 150; longitude += 30) {
            const auto text = QString::number(longitude) + QStringLiteral("°");
            const double x = origin.x() + longitude * pixelsPerDegree - painter.fontMetrics().horizontalAdvance(text) / 2.0;
            if (photo) {
                QPainterPath letters;
                letters.addText(QPointF(x, y), painter.font(), text);
                painter.strokePath(letters, QPen(labelBackground, 2));
                painter.fillPath(letters, degreeColor);
            } else {
                painter.drawText(QPointF(x, y), text);
            }
        }
    }

    painter.save();
    auto creditFont = painter.font();
    creditFont.setPixelSize(11);
    painter.setFont(creditFont);
    const auto credit = photo ? QStringLiteral("NASA Earth Observatory · Reto Stöckli")
                              : QStringLiteral("Natural Earth · World Atlas");
    const auto textWidth = painter.fontMetrics().horizontalAdvance(credit);
    if (textWidth + 18 < view.width()) {
        const QRectF label(view.right() - textWidth - 14, view.bottom() - 20, textWidth + 8, 15);
        painter.setPen(Qt::NoPen);
        painter.setBrush(labelBackground);
        painter.drawRoundedRect(label, 3, 3);
        painter.setPen(QColor(177, 201, 216));
        painter.drawText(label, Qt::AlignCenter, credit);
    }
    painter.restore();

    for (int tile = firstTile; tile <= lastTile; ++tile) {
        const auto offset = origin + QPointF(tile * world.width() * pixelsPerDegree, 0);
        if (observer_) {
            paintMarker(painter, view, offset + *observer_ * pixelsPerDegree, tr("Beobachter"), observerColor, false);
        }
        if (satellite_) {
            paintMarker(painter, view, offset + *satellite_ * pixelsPerDegree, satelliteName_, trackColor, true);
        }
    }
    painter.setPen(QColor(52, 83, 102));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(view.adjusted(0.5, 0.5, -0.5, -0.5));
}

void SatMapPage::wheelEvent(QWheelEvent* event)
{
    const auto position = event->position();
    const auto steps = event->angleDelta().y() / 120.0;
    if (!mapRect().contains(position) || steps == 0.0 ||
        (steps < 0 && zoom_ == 1.0) || (steps > 0 && zoom_ == maxZoom)) {
        event->ignore();
        return;
    }
    setZoom(zoom_ * std::pow(1.25, steps), position);
    event->accept();
}

void SatMapPage::mousePressEvent(QMouseEvent* event)
{
    const auto position = mousePosition(*event);
    if (event->button() == Qt::LeftButton && zoom_ > 1.0 && mapRect().contains(position)) {
        setFocus(Qt::MouseFocusReason);
        dragPosition_ = position;
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void SatMapPage::mouseDoubleClickEvent(QMouseEvent* event)
{
    const auto position = mousePosition(*event);
    if (event->button() != Qt::LeftButton || !mapRect().contains(position)) {
        event->ignore();
        return;
    }
    const double pixelsPerDegree = scale();
    const auto point = (position - mapOrigin(pixelsPerDegree)) / pixelsPerDegree;
    // At overview zoom only the central tile is drawn. Higher zooms repeat it horizontally.
    if (point.y() < world.top() || point.y() > world.bottom() || (zoom_ == 1.0 && !world.contains(point))) {
        event->ignore();
        return;
    }
    finishPan();
    setFocus(Qt::MouseFocusReason);
    event->accept();
    emit observerLocationSelected(-point.y(), std::remainder(point.x(), world.width()));
}

void SatMapPage::mouseMoveEvent(QMouseEvent* event)
{
    if (dragPosition_) {
        const auto position = mousePosition(*event);
        const auto delta = position - *dragPosition_;
        if (panning_ || delta.manhattanLength() >= QApplication::startDragDistance()) {
            if (!panning_) {
                panning_ = true;
                setCursor(Qt::ClosedHandCursor);
            }
            panBy(delta);
            dragPosition_ = position;
        }
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void SatMapPage::mouseReleaseEvent(QMouseEvent* event)
{
    if (dragPosition_ && event->button() == Qt::LeftButton) {
        finishPan();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void SatMapPage::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        setZoom(zoom_ * 1.5);
        return;
    case Qt::Key_Minus:
        setZoom(zoom_ / 1.5);
        return;
    case Qt::Key_0:
        setZoom(1.0);
        return;
    default:
        break;
    }
    if (zoom_ > 1.0) {
        const double step = 32.0;
        switch (event->key()) {
        case Qt::Key_Left:
            panBy({step, 0});
            return;
        case Qt::Key_Right:
            panBy({-step, 0});
            return;
        case Qt::Key_Up:
            panBy({0, step});
            return;
        case Qt::Key_Down:
            panBy({0, -step});
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

} // namespace kmdigi
