#pragma once

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QWidget>

#include <optional>

class QComboBox;
class QJsonObject;
class QLabel;
class QPushButton;
class QSettings;

namespace kmdigi {

class SatMapPage final : public QWidget {
    Q_OBJECT

public:
    explicit SatMapPage(QSettings& settings, QWidget* parent = nullptr);

    void setSatellite(const QString& name, const QJsonObject& map);

signals:
    void observerLocationSelected(double latitude, double longitude);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    QRectF mapRect() const;
    double scale() const;
    QPointF boundedCenter(double pixelsPerDegree) const;
    QPointF mapOrigin(double pixelsPerDegree) const;
    void setZoom(double value, std::optional<QPointF> anchor = std::nullopt);
    void panBy(QPointF pixels);
    void finishPan();
    void updateStatus();

    QWidget* view_;
    QLabel* status_;
    QComboBox* layer_;
    QPushButton* zoomIn_;
    QPushButton* zoomOut_;
    QPushButton* reset_;
    QString satelliteName_;
    std::optional<QPointF> satellite_;
    std::optional<QPointF> observer_;
    QPainterPath past_;
    QPainterPath future_;
    QPainterPath footprint_;
    QPainterPath outline_;
    QImage earthImage_;
    double zoom_ = 1.0;
    QPointF center_;
    std::optional<QPointF> dragPosition_;
    bool panning_ = false;
};

} // namespace kmdigi
