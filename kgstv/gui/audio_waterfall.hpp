#pragma once

#include <QImage>
#include <QWidget>

#include <array>
#include <complex>

#include <liquid/liquid.h>

class AudioWaterfall final : public QWidget {
public:
    explicit AudioWaterfall(QWidget* parent = nullptr);
    ~AudioWaterfall() override;

    void append(const QByteArray& pcm);
    void reset();
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void appendSpectrum();

    static constexpr int fftSize = 2048;
    static constexpr int hop = 600;
    static constexpr int columns = 400;
    static constexpr int historyRows = 120;

    std::array<float, fftSize> samples_{};
    std::array<float, fftSize> window_{};
    std::array<std::complex<float>, fftSize> input_{};
    std::array<std::complex<float>, fftSize> spectrum_{};
    fftplan fft_;
    float powerScale_ = 0;
    int cursor_ = 0;
    int untilSpectrum_ = fftSize;

    QImage history_{columns, historyRows, QImage::Format_RGB32};
    int newestRow_ = 0;
};
