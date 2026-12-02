#include "waterfall.hpp"
#include "language.hpp"
#include "settings.hpp"

#include <KMaudio/SpectrumPacket.hpp>

#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <QVariant>
#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>

namespace kmdigi {
namespace {

constexpr int standardHistorySeconds = 6;
constexpr int textHistorySeconds = 12;
constexpr int minimumDb = -120;
constexpr int maximumDb = 0;
constexpr int minimumSpanDb = 8;
constexpr int defaultMinDb = -82;
constexpr int defaultMaxDb = -24;
constexpr double binWidth = kmaudio::binWidthHz(kmaudio::spectrumBins);
constexpr QColor border(45, 62, 80);
constexpr QColor grid(33, 52, 67);
constexpr QColor text(153, 181, 204);
constexpr QColor trace(90, 218, 242);

QRgb color(float value)
{
    constexpr std::array colors{QColor(8, 14, 24), QColor(12, 34, 70),
        QColor(14, 91, 141), QColor(33, 191, 212), QColor(155, 239, 225),
        QColor(252, 214, 143)};
    const auto position = std::clamp(value, 0.0f, 1.0f) * (colors.size() - 1);
    const auto first = std::min(static_cast<int>(position), int(colors.size()) - 2);
    const auto fraction = position - first;
    const auto blend = [fraction](int a, int b) { return int(std::lround(a + (b - a) * fraction)); };
    return qRgb(blend(colors[first].red(), colors[first + 1].red()),
                blend(colors[first].green(), colors[first + 1].green()),
                blend(colors[first].blue(), colors[first + 1].blue()));
}

} // namespace

class WaterfallPlot final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::WaterfallPlot)

public:
    explicit WaterfallPlot(QWidget* parent)
        : QWidget(parent)
    {
        setMinimumHeight(163);
    }

    void setProfile(const ModeSpec& mode, bool compact)
    {
        compact_ = compact;
        name_ = mode.name;
        profile_ = mode.waterfall;
        horizontal_ = profile_.resolution == kmaudio::SpectrumResolution::waterfallText;
        historySeconds_ = horizontal_ ? textHistorySeconds : standardHistorySeconds;
        const auto rows = historySeconds_ * 1000 / kmaudio::spectrumFramePeriod(profile_.resolution);
        history_.clear();
        history_.resize(rows);
        const auto bins = kmaudio::waterfallBins(profile_.resolution);
        waterfallBinWidth_ = kmaudio::binWidthHz(bins);
        colors_ = QImage(bins, rows, QImage::Format_RGB32);
        clear();
    }

    void clear()
    {
        head_ = 0;
        count_ = 0;
        spectrum_.clear();
        update();
    }

    void addFrame(const QVector<float>& spectrum, const QVector<float>& waterfall)
    {
        if (spectrum.size() != kmaudio::spectrumBins) {
            return;
        }
        spectrum_ = spectrum;
        if (!waterfall.isEmpty() && waterfall.size() == colors_.width()) {
            const auto rows = colors_.height();
            head_ = (head_ + rows - 1) % rows;
            history_[head_] = waterfall;
            colorRow(head_);
            count_ = std::min(rows, count_ + 1);
        }
        update();
    }

    void setRange(int low, int high)
    {
        min_ = low;
        max_ = high;
        for (int i = 0; i < count_; ++i) {
            colorRow((head_ + i) % colors_.height());
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(13, 20, 29));
        painter.setPen(border);
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
        if (profile_.highHz <= profile_.lowHz || profile_.gridHz <= 0) {
            return;
        }
        QFont font = painter.font();
        font.setPointSizeF(std::max(8.0, font.pointSizeF() - 1.0));
        painter.setFont(font);

        const auto plotWidth = width() - 66.0;
        const auto gap = horizontal_ ? 24.0 : 3.0;
        const auto textHeight = std::min(std::clamp(plotWidth / 9.0, 64.0, 150.0),
                                         height() - 30.0 - gap - 24.0 - 37.0);
        const auto spectrumHeight = horizontal_ ? height() - 30.0 - gap - 24.0 - textHeight :
                                                 std::max(37.0, height() * 0.27);
        const QRectF spectrum(48, 30, plotWidth, spectrumHeight);
        const QRectF waterfall(spectrum.left(), spectrum.bottom() + gap, plotWidth,
                               height() - spectrum.bottom() - gap - 24);
        const auto x = [&](double hz) {
            return spectrum.left() + spectrum.width() *
                   (hz - profile_.lowHz) / (profile_.highHz - profile_.lowHz);
        };
        const auto y = [&](double db) {
            return spectrum.bottom() - spectrum.height() *
                   std::clamp((db - min_) / (max_ - min_), 0.0, 1.0);
        };

        painter.setPen(text);
        painter.drawText(QRectF(11, 3, width() - 22, 19), Qt::AlignLeft | Qt::AlignVCenter,
                         QCoreApplication::translate("Modes", name_));
        if (!spectrum_.isEmpty()) {
            const auto from = int(std::ceil(profile_.lowHz / binWidth));
            const auto to = int(std::floor(profile_.highHz / binWidth));
            const auto peak = *std::max_element(spectrum_.cbegin() + from, spectrum_.cbegin() + to + 1);
            painter.drawText(QRectF(11, 3, width() - 22, 19), Qt::AlignRight | Qt::AlignVCenter,
                             tr("%1 dBFS").arg(peak, 0, 'f', 1));
        }
        painter.fillRect(waterfall, QColor(8, 14, 24));
        if (count_) {
            painter.save();
            auto imageArea = waterfall;
            if (horizontal_) {
                // Frequencies increase downwards, newer samples arrive at the right.
                painter.translate(waterfall.right(), waterfall.top());
                painter.rotate(90.0);
                imageArea = QRectF(0, 0, waterfall.height(), waterfall.width());
            }
            const auto first = std::min(count_, colors_.height() - head_);
            drawHistory(painter, imageArea, head_, 0, first);
            if (first < count_) {
                drawHistory(painter, imageArea, 0, first, count_ - first);
            }
            painter.restore();
        }

        if (profile_.bandHighHz > profile_.bandLowHz) {
            painter.fillRect(QRectF(QPointF(x(profile_.bandLowHz), spectrum.top()),
                                    QPointF(x(profile_.bandHighHz), spectrum.bottom())),
                             QColor(26, 95, 88, 85));
        }

        for (int i = 0; i <= 2; ++i) {
            const auto db = max_ - i * (max_ - min_) / 2;
            const auto row = y(db);
            painter.setPen(grid);
            painter.drawLine(QPointF(spectrum.left(), row), QPointF(spectrum.right(), row));
            painter.setPen(text);
            painter.drawText(QRectF(1, row - 7, 41, 14), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(db));
        }

        const auto frequencyAxis = horizontal_ ? spectrum.bottom() : waterfall.bottom();
        for (auto hz = profile_.lowHz; hz <= profile_.highHz; hz += profile_.gridHz) {
            const auto column = x(hz);
            painter.setPen(QColor(43, 63, 82, 145));
            painter.drawLine(QPointF(column, spectrum.top()), QPointF(column, frequencyAxis));
            const auto number = compact_ ? hz / 1000 : hz;
            const auto label = hz == profile_.highHz
                ? (compact_ ? tr("%1 kHz").arg(number) : tr("%1 Hz").arg(number))
                : QString::number(number);
            const auto labelWidth = painter.fontMetrics().horizontalAdvance(label) + 4;
            const auto lastLabelRight = column + (compact_ ? 14 : 0);
            const auto labelRect = hz == profile_.highHz
                ? QRectF(lastLabelRight - labelWidth, frequencyAxis, labelWidth, 20)
                : QRectF(column - labelWidth / 2.0, frequencyAxis, labelWidth, 20);
            painter.setPen(text);
            painter.drawText(labelRect, (hz == profile_.highHz ? Qt::AlignRight : Qt::AlignHCenter)
                                            | Qt::AlignVCenter, label);
        }

        painter.setPen(text);
        if (horizontal_) {
            drawTextAxes(painter, waterfall);
        } else {
            painter.drawText(QRectF(1, waterfall.top(), 41, 15), Qt::AlignRight, tr("0 s"));
            painter.drawText(QRectF(1, waterfall.bottom() - 15, 41, 15), Qt::AlignRight,
                             tr("−%1 s").arg(historySeconds_));
        }
        painter.setPen(border);
        painter.drawRect(spectrum);
        painter.drawRect(waterfall);

        if (!spectrum_.isEmpty()) {
            QPainterPath path;
            const auto from = int(std::ceil(profile_.lowHz / binWidth));
            const auto to = int(std::floor(profile_.highHz / binWidth));
            path.moveTo(x(from * binWidth), y(spectrum_[from]));
            for (int i = from + 1; i <= to; ++i) {
                path.lineTo(x(i * binWidth), y(spectrum_[i]));
            }
            painter.setPen(trace);
            painter.drawPath(path);
        }

        for (std::size_t i = 0; i < profile_.markers.size(); ++i) {
            const auto& marker = profile_.markers[i];
            const auto column = x(marker.hz);
            const QColor markerColor = marker.hz == profile_.bandLowHz ||
                                       marker.hz == profile_.bandHighHz
                ? QColor(242, 191, 105) : QColor(110, 221, 188);
            painter.setPen(QPen(markerColor, 1, Qt::DashLine));
            const auto markerBottom = marker.showInWaterfall ? waterfall.bottom() : spectrum.bottom();
            painter.drawLine(QPointF(column, spectrum.top()), QPointF(column, markerBottom));
            const auto label = marker.label.isEmpty() ? QString::number(marker.hz)
                : tr("%1 %2").arg(marker.label).arg(marker.hz);
            const int width = painter.fontMetrics().horizontalAdvance(label) + 6;
            const auto next = i + 1 < profile_.markers.size()
                ? x(profile_.markers[i + 1].hz) - 2 : spectrum.right();
            int left = column + width + 3 <= next
                ? int(column + 3) : int(column) - width - 3;
            auto top = spectrum.top() + 2;
            if (left < spectrum.left()) {
                left = int(column + 3);
                top += 15;
            }
            const QRectF labelRect(left, top, width, 15);
            painter.fillRect(labelRect, QColor(13, 20, 29, 225));
            painter.setPen(markerColor);
            painter.drawText(labelRect, Qt::AlignCenter, label);
        }
    }

private:
    void drawTextAxes(QPainter& painter, const QRectF& area) const
    {
        painter.drawText(QRectF(1, area.top(), 41, 15), Qt::AlignRight,
                         tr("%1 Hz").arg(profile_.lowHz));
        painter.drawText(QRectF(1, area.bottom() - 15, 41, 15), Qt::AlignRight,
                         QString::number(profile_.highHz));
        for (int i = 0; i <= 4; ++i) {
            const auto x = area.left() + area.width() * i / 4;
            const auto label = i == 4 ? tr("0 s") : tr("−%1 s").arg(historySeconds_ * (4 - i) / 4);
            const auto left = std::clamp(x - 25.0, area.left(), area.right() - 50.0);
            const auto alignment = i == 0 ? Qt::AlignLeft : i == 4 ? Qt::AlignRight : Qt::AlignHCenter;
            painter.drawText(QRectF(left, area.bottom(), 50, 20), alignment | Qt::AlignVCenter, label);
        }
    }

    void colorRow(int index)
    {
        auto* row = reinterpret_cast<QRgb*>(colors_.scanLine(index));
        for (int i = 0; i < colors_.width(); ++i) {
            row[i] = color((history_[index][i] - min_) / (max_ - min_));
        }
    }

    void drawHistory(QPainter& painter, const QRectF& area, int imageRow, int first, int count) const
    {
        const auto rowHeight = area.height() / colors_.height();
        const QRectF source(profile_.lowHz / waterfallBinWidth_ + 0.5, imageRow,
                            (profile_.highHz - profile_.lowHz) / waterfallBinWidth_, count);
        const QRectF target(area.left(), area.top() + first * rowHeight,
                            area.width(), count * rowHeight);
        painter.drawImage(target, colors_, source);
    }

    const char* name_ = "";
    WaterfallProfile profile_{};
    QImage colors_;
    QVector<float> spectrum_;
    double waterfallBinWidth_ = binWidth;
    QVector<QVector<float>> history_;
    int historySeconds_ = standardHistorySeconds;
    bool horizontal_ = false;
    bool compact_ = false;
    int head_ = 0;
    int count_ = 0;
    int min_ = defaultMinDb;
    int max_ = defaultMaxDb;
};

Waterfall::Waterfall(QSettings& config, QWidget* parent)
    : QWidget(parent), config_(config), plot_(new WaterfallPlot(this)), rangeControls_(new QWidget(this)),
      low_(new QSlider(Qt::Vertical, this)), high_(new QSlider(Qt::Vertical, this)),
      lowValue_(new QLabel(this)), highValue_(new QLabel(this))
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 7, 8, 7);
    auto* ranges = new QHBoxLayout(rangeControls_);
    ranges->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(rangeControls_);
    low_->setObjectName(QStringLiteral("waterfallMinDb"));
    high_->setObjectName(QStringLiteral("waterfallMaxDb"));

    const auto addRange = [&](QSlider* slider, QLabel* label, int value) {
        auto* column = new QVBoxLayout;
        column->setSpacing(2);
        auto* title = new QLabel;
        title->setAlignment(Qt::AlignCenter);
        slider->setRange(minimumDb, maximumDb);
        slider->setValue(value);
        label->setAlignment(Qt::AlignCenter);
        label->setMinimumWidth(40);
        column->addWidget(title);
        column->addWidget(slider, 1, Qt::AlignHCenter);
        column->addWidget(label);
        ranges->addLayout(column);
        return title;
    };
    auto* minimumLabel = addRange(low_, lowValue_, defaultMinDb);
    auto* maximumLabel = addRange(high_, highValue_, defaultMaxDb);
    layout->addWidget(plot_, 1);

    const auto saveRange = [this] {
        if (!rangeKey_.isEmpty()) {
            config_.setValue(rangeKey_, QVariantList{low_->value(), high_->value()});
        }
        updateRange();
    };
    connect(low_, &QSlider::valueChanged, this, [this, saveRange](int value) {
        const QSignalBlocker blocker(low_);
        low_->setValue(std::min(value, high_->value() - minimumSpanDb));
        saveRange();
    });
    connect(high_, &QSlider::valueChanged, this, [this, saveRange](int value) {
        const QSignalBlocker blocker(high_);
        high_->setValue(std::max(value, low_->value() + minimumSpanDb));
        saveRange();
    });
    retranslateOnLanguageChange(this, [this, minimumLabel, maximumLabel] {
        minimumLabel->setText(tr("Min"));
        maximumLabel->setText(tr("Max"));
        low_->setAccessibleName(minimumLabel->text());
        high_->setAccessibleName(maximumLabel->text());
        updateRange();
        plot_->update();
    });
}

void Waterfall::setProfile(const ModeSpec& mode, bool compact)
{
    rangeControls_->setVisible(!compact);
    plot_->setProfile(mode, compact);
}

void Waterfall::setRangeProfile(const QString& id, int receiveMode)
{
    auto key = settings::waterfallRanges + id;
    if (id == QStringLiteral("kgstv")) {
        key += QLatin1Char('/') + QString::number(receiveMode);
    }
    if (key == rangeKey_) {
        return;
    }
    rangeKey_ = key;

    const QVariantList saved = config_.value(rangeKey_, QVariantList{
        config_.value(settings::legacyWaterfallMinDb, defaultMinDb),
        config_.value(settings::legacyWaterfallMaxDb, defaultMaxDb)
    }).toList();
    bool minOk = false, maxOk = false;
    const auto low = saved.value(0).toInt(&minOk);
    const auto high = saved.value(1).toInt(&maxOk);
    const bool valid = saved.size() == 2 && minOk && maxOk && low >= minimumDb &&
                       high >= minimumDb + minimumSpanDb && high <= maximumDb &&
                       low <= high - minimumSpanDb;

    const QSignalBlocker blockLow(low_);
    const QSignalBlocker blockHigh(high_);
    low_->setValue(valid ? low : defaultMinDb);
    high_->setValue(valid ? high : defaultMaxDb);
    updateRange();
}

void Waterfall::updateRange()
{
    lowValue_->setText(tr("%1 dB").arg(low_->value()));
    highValue_->setText(tr("%1 dB").arg(high_->value()));
    plot_->setRange(low_->value(), high_->value());
}

void Waterfall::addFrame(const QVector<float>& spectrum, const QVector<float>& waterfall)
{
    plot_->addFrame(spectrum, waterfall);
}
void Waterfall::clear() { plot_->clear(); }

} // namespace kmdigi
