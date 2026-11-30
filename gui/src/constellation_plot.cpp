#include "constellation_plot.hpp"
#include "language.hpp"

#include <QPainter>
#include <QtEndian>

#include <algorithm>

namespace kmdigi {

ConstellationPlot::ConstellationPlot(QWidget* parent) : QWidget(parent)
{
    setFixedWidth(164);
    timeout_.setSingleShot(true);
    timeout_.setInterval(750);
    connect(&timeout_, &QTimer::timeout, this, &ConstellationPlot::clear);
    clear();
    retranslateOnLanguageChange(this, [this] { updateLabels(); });
    hide();
}

void ConstellationPlot::setModulation(const QString& modulation)
{
    modulation_ = modulation;
    updateLabels();
}

void ConstellationPlot::clear()
{
    timeout_.stop();
    points_.clear();
    locked_ = false;
    updateState();
}

void ConstellationPlot::setPoints(bool locked, std::string_view bytes, int scale)
{
    constexpr std::size_t pairBytes = 2 * sizeof(qint16);
    points_.resize(int(bytes.size() / pairBytes));
    const auto* data = bytes.data();
    for (auto& point : points_) {
        point = QPointF(qFromLittleEndian<qint16>(data) / qreal(scale),
                        qFromLittleEndian<qint16>(data + sizeof(qint16)) / qreal(scale));
        data += pairBytes;
    }
    locked_ = locked;
    timeout_.start();
    updateState();
}

void ConstellationPlot::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const auto frame = rect().adjusted(0, 7, -9, -8);
    auto font = painter.font();
    font.setPointSizeF(std::max(8.0, font.pointSizeF() - 1.0));
    painter.setFont(font);
    painter.fillRect(frame, QColor(13, 20, 29));
    painter.setPen(QColor(45, 62, 80));
    painter.drawRect(frame);
    painter.setPen(QColor(153, 181, 204));
    painter.drawText(QRect(10, 11, frame.width() - 20, 21), Qt::AlignVCenter | Qt::AlignLeft,
                     modulation_);
    painter.drawText(QRect(0, height() - 32, frame.width(), 20), Qt::AlignCenter, state_);

    const QPointF origin = QRectF(frame).center();
    const qreal radius = std::min(frame.width() - 24, frame.height() - 54) / 2.0;
    const QRectF graph(origin - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius));
    painter.setPen(QColor(49, 72, 90));
    painter.drawLine(QPointF(graph.left(), origin.y()), QPointF(graph.right(), origin.y()));
    painter.drawLine(QPointF(origin.x(), graph.top()), QPointF(origin.x(), graph.bottom()));
    painter.setPen(QColor(153, 181, 204));
    painter.drawText(QPointF(graph.right() - 7, origin.y() - 5), QStringLiteral("I"));
    painter.drawText(QPointF(origin.x() + 5, graph.top() + 10), QStringLiteral("Q"));

    painter.setClipRect(graph);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(locked_ ? QColor(90, 218, 242, 220) : QColor(133, 167, 195, 160));
    const auto scale = radius / 1.6;
    for (const auto& point : points_) {
        painter.drawEllipse(origin + QPointF(point.x(), -point.y()) * scale, 1.5, 1.5);
    }
}

void ConstellationPlot::updateLabels()
{
    if (!modulation_.isEmpty()) {
        setAccessibleName(tr("%1-Konstellation").arg(modulation_));
    }
    updateState();
}

void ConstellationPlot::updateState()
{
    const auto state = !timeout_.isActive() ? tr("Warte auf Empfang")
                                             : (locked_ ? tr("Synchronisiert") : tr("Suche Signal"));
    if (state_ != state) {
        state_ = state;
        setAccessibleDescription(state_);
    }
    update();
}

} // namespace kmdigi
