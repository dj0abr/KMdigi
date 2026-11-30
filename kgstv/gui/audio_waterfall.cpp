#include "audio_waterfall.hpp"

#include <KMkgstv/KMkgstv.hpp>

#include <QByteArray>
#include <QPainter>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {

constexpr int lowHz = 500;
constexpr int highHz = 2500;
constexpr std::array tuningMarkers{1200, 1500, 1800};
constexpr QRgb background = qRgb(8, 16, 28);
constexpr double tau = 6.283185307179586;

const auto colorRamp = [] {
    constexpr std::array colors{background, qRgb(17, 35, 69), qRgb(20, 87, 135),
                                qRgb(41, 163, 188), qRgb(155, 222, 217), qRgb(255, 221, 153)};
    std::array<QRgb, 256> ramp{};
    for (std::size_t i = 0; i < ramp.size(); ++i) {
        const auto position = double(i) * (colors.size() - 1) / (ramp.size() - 1);
        const auto stop = std::min(static_cast<std::size_t>(position), colors.size() - 2);
        const auto blend = [part = position - stop](int a, int b) {
            return static_cast<int>(a + part * (b - a) + 0.5);
        };
        const auto from = colors[stop];
        const auto to = colors[stop + 1];
        ramp[i] = qRgb(blend(qRed(from), qRed(to)), blend(qGreen(from), qGreen(to)),
                       blend(qBlue(from), qBlue(to)));
    }
    return ramp;
}();

} // namespace

AudioWaterfall::AudioWaterfall(QWidget* parent)
    : QWidget(parent),
      fft_(fft_create_plan(fftSize, input_.data(), spectrum_.data(), LIQUID_FFT_FORWARD, 0))
{
    if (!fft_) {
        throw std::runtime_error("Could not initialize the LiquidDSP audio FFT");
    }
    setObjectName(QStringLiteral("audioWaterfall"));
    setAccessibleName(tr("Audio-Wasserfall"));
    setMinimumHeight(132);

    float sum = 0;
    for (int i = 0; i < fftSize; ++i) {
        window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(tau * i / (fftSize - 1)));
        sum += window_[i];
    }
    // Normalize positive-frequency bins to the power of a full-scale sinusoid.
    powerScale_ = 4.f / (sum * sum);
    reset();
}

AudioWaterfall::~AudioWaterfall()
{
    fft_destroy_plan(fft_);
}

QSize AudioWaterfall::sizeHint() const
{
    return QSize(660, 176);
}

void AudioWaterfall::reset()
{
    cursor_ = 0;
    untilSpectrum_ = fftSize;
    newestRow_ = 0;
    history_.fill(background);
    update();
}

void AudioWaterfall::append(const QByteArray& pcm)
{
    bool changed = false;
    for (int i = 0; i + 1 < pcm.size(); i += 2) {
        samples_[cursor_] = qFromLittleEndian<qint16>(pcm.constData() + i) / 32768.f;
        cursor_ = (cursor_ + 1) % fftSize;
        if (--untilSpectrum_ == 0) {
            appendSpectrum();
            untilSpectrum_ = hop;
            changed = true;
        }
    }
    if (changed) {
        update();
    }
}

void AudioWaterfall::appendSpectrum()
{
    for (int i = 0; i < fftSize; ++i) {
        input_[i] = samples_[(cursor_ + i) % fftSize] * window_[i];
    }
    fft_execute(fft_);
    newestRow_ = (newestRow_ + historyRows - 1) % historyRows;
    auto* row = reinterpret_cast<QRgb*>(history_.scanLine(newestRow_));
    for (int column = 0; column < columns; ++column) {
        const auto frequency = lowHz + (column + 0.5) * (highHz - lowHz) / columns;
        const auto bin = frequency * fftSize / kmkgstv::KgstvInterface::sampleRate;
        const auto base = static_cast<int>(bin);
        const auto weight = bin - base;
        const auto power = powerScale_ * ((1 - weight) * std::norm(spectrum_[base]) +
                                          weight * std::norm(spectrum_[base + 1]));
        constexpr double minDb = -85;
        constexpr double maxDb = -18;
        const auto db = 10 * std::log10(std::max(power, 1.e-12));
        const auto intensity = std::clamp((db - minDb) / (maxDb - minDb), 0., 1.);
        row[column] = colorRamp[static_cast<std::size_t>(intensity * (colorRamp.size() - 1))];
    }
}

void AudioWaterfall::paintEvent(QPaintEvent*)
{
    QPainter draw(this);
    draw.fillRect(rect(), QColor(15, 24, 37));
    const auto metrics = draw.fontMetrics();
    const auto padding = metrics.horizontalAdvance(tr("2500 Hz")) / 2.0 + 6;
    const auto rulerHeight = metrics.height() + 10;
    const QRectF plot(padding, rulerHeight, width() - 2 * padding, height() - rulerHeight - 4);
    if (plot.isEmpty()) {
        return;
    }
    const auto rowHeight = plot.height() / historyRows;
    const auto first = historyRows - newestRow_;
    draw.drawImage(QRectF(plot.left(), plot.top(), plot.width(), first * rowHeight), history_,
                   QRectF(0, newestRow_, columns, first));
    if (newestRow_ != 0) {
        draw.drawImage(QRectF(plot.left(), plot.top() + first * rowHeight,
                              plot.width(), newestRow_ * rowHeight), history_,
                       QRectF(0, 0, columns, newestRow_));
    }
    draw.setPen(QColor(61, 81, 103));
    draw.drawRect(plot);

    const auto xFor = [&](int frequency) {
        return plot.left() + (frequency - lowHz) * plot.width() / (highHz - lowHz);
    };
    const auto label = [&](int frequency, const QString& text) {
        draw.drawText(QRectF(xFor(frequency) - padding, 0, 2 * padding, rulerHeight),
                      Qt::AlignCenter, text);
    };
    draw.setPen(QColor(175, 192, 211));
    label(lowHz, tr("%1 Hz").arg(lowHz));
    label(highHz, tr("%1 Hz").arg(highHz));
    for (const auto frequency : tuningMarkers) {
        const bool center = frequency == 1500;
        const auto color = center ? QColor(255, 207, 102) : QColor(127, 217, 232);
        const auto column = xFor(frequency);
        draw.setPen(QPen(color, center ? 1.5 : 1.0, Qt::DashLine));
        draw.drawLine(QPointF(column, plot.top()), QPointF(column, plot.bottom()));
        draw.setPen(color);
        label(frequency, QString::number(frequency));
    }
}
