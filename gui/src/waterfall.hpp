#pragma once

#include "modes.hpp"

#include <QCoreApplication>

class QLabel;
class QSlider;

namespace kmdigi {

class WaterfallPlot;

class Waterfall final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::Waterfall)

public:
    explicit Waterfall(QSettings& config, QWidget* parent = nullptr);

    void setProfile(const ModeSpec& mode, bool compact = false);
    void setRangeProfile(const QString& id, int receiveMode);
    void addFrame(const QVector<float>& spectrum, const QVector<float>& waterfall);
    void clear();

private:
    void updateRange();

    QSettings& config_;
    QString rangeKey_;
    WaterfallPlot* plot_;
    QWidget* rangeControls_;
    QSlider* low_;
    QSlider* high_;
    QLabel* lowValue_;
    QLabel* highValue_;
};

} // namespace kmdigi
