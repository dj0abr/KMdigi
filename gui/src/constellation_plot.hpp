#pragma once

#include <QCoreApplication>
#include <QPointF>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <string_view>

namespace kmdigi {

class ConstellationPlot final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::ConstellationPlot)

public:
    explicit ConstellationPlot(QWidget* parent);

    void setModulation(const QString& modulation);
    void clear();
    // The caller validates the packet before passing its signed LE I/Q pairs.
    void setPoints(bool locked, std::string_view points, int scale);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void updateLabels();
    void updateState();

    QVector<QPointF> points_;
    QTimer timeout_;
    QString modulation_;
    QString state_;
    bool locked_ = false;
};

} // namespace kmdigi
