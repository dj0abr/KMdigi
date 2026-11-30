// SPDX-License-Identifier: GPL-3.0-or-later
// Streaming adaptation of hs-stv external/qo100-rx/src/rx_probe.cpp.
#include "receiver.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kmhsmodem::detail {
namespace {

constexpr double radians = 6.28318530717958647692;

} // namespace

Receiver::Receiver(Mode mode)
    : mode_(parameters(mode)),
      frames_(mode),
      pilot_(mode_.sampleRate),
      resampler_(msresamp_rrrf_create(float(mode_.sampleRate) / wire::sampleRate, 80),
                 msresamp_rrrf_destroy),
      mixer_(nco_crcf_create(LIQUID_NCO), nco_crcf_destroy),
      decimator_(firdecim_crcf_create_kaiser(mode_.rxDecimation, 8, 40), firdecim_crcf_destroy),
      tracker_(km_symtrack_cccf_create(LIQUID_FIRFILT_RRC, 4, 7, .2f,
                  mode == Mode::apsk8 ? LIQUID_MODEM_APSK8 : LIQUID_MODEM_QPSK),
               km_symtrack_cccf_destroy)
{
    if (!resampler_ || !mixer_ || !decimator_ || !tracker_) {
        throw std::runtime_error("Cannot initialize HS-Modem receiver");
    }
    nco_crcf_set_frequency(mixer_.get(), radians * center_ / mode_.sampleRate);
    firdecim_crcf_set_scale(decimator_.get(), 1.f / mode_.rxDecimation);
}

void Receiver::resetStream()
{
    images_.resetStream();
    pilot_.reset();
    samples_ = lastFrame_ = lastImageFrame_ = 0;
    recentFrames_.clear();
    rejected_.clear();
    trialStart_ = previousCandidate_ = lockStarted_ = -1;
    stableEstimates_ = 0;
    pcmUsed_ = 0;
    silent_ = false;
    center_ = 1500;
    nco_crcf_reset(mixer_.get());
    nco_crcf_set_frequency(mixer_.get(), radians * center_ / mode_.sampleRate);
    msresamp_rrrf_reset(resampler_.get());
    resetTracking();
}

void Receiver::resetTracking()
{
    km_symtrack_cccf_reset(tracker_.get(), 0xff);
    firdecim_crcf_reset(decimator_.get());
    pending_ = 0;
    frames_.reset();
    lastTrackingReset_ = samples_;
}

std::optional<ReceiveBlock> Receiver::push(const std::uint8_t* pcm, std::size_t samples)
{
    std::optional<ReceiveBlock> result;
    for (std::size_t n = 0; n < samples; ++n) {
        const int bits = pcm[2 * n] | (pcm[2 * n + 1] << 8);
        pcm_[pcmUsed_++] = (bits < 32768 ? bits : bits - 65536) / 32768.f;
        if (pcmUsed_ == pcm_.size()) {
            std::array<float, 4 * inputBlock + 32> native;
            unsigned count = 0;
            if (msresamp_rrrf_execute(resampler_.get(), pcm_.data(), pcmUsed_,
                                     native.data(), &count) != LIQUID_OK) {
                throw std::runtime_error("Cannot resample HS-Modem receive PCM");
            }
            result = process(native.data(), count);
            pcmUsed_ = 0;
        }
    }
    return result;
}

ReceiveBlock Receiver::process(const float* input, unsigned count)
{
    ReceiveBlock result;
    unsigned symbols = 0;
    // Short audio dropouts can otherwise leave the AGC and equalizer at
    // unusable settings even though the next air frame is intact.
    const unsigned activityBlock = mode_.sampleRate / 100;
    for (unsigned at = 0; at < count; at += activityBlock) {
        const unsigned end = std::min(at + activityBlock, count);
        const bool quiet = std::all_of(input + at, input + end,
            [](float value) { return !std::isfinite(value) || std::abs(value) < 1e-6f; });
        if (quiet) {
            samples_ += end - at;
            silent_ = true;
            continue;
        }
        if (silent_) {
            result.pointCount = 0;
            resetTracking();
            silent_ = false;
        }
        for (unsigned n = at; n < end; ++n) {
            const float value = std::isfinite(input[n]) ? input[n] : 0;
            ++samples_;
            nco_crcf_step(mixer_.get());
            nco_crcf_mix_down(mixer_.get(), {value, value}, &group_[pending_++]);
            if (pending_ != mode_.rxDecimation) {
                continue;
            }
            pending_ = 0;

            liquid_float_complex down, points[8];
            unsigned written = 0;
            unsigned symbol = 0;
            firdecim_crcf_execute(decimator_.get(), group_.data(), &down);
            km_symtrack_execute(tracker_.get(), down, points, &written, &symbol);
            if (!written) {
                continue;
            }
            bool finite = std::isfinite(nco_crcf_get_frequency(tracker_->nco));
            for (unsigned i = 0; i < written; ++i) {
                finite = finite && std::isfinite(points[i].real) && std::isfinite(points[i].imag);
            }
            if (!finite) {
                resetTracking();
                continue;
            }

            for (unsigned i = 0; i < written; ++i) {
                if (++symbols % 4 == 0 && result.pointCount < result.points.size()) {
                    result.points[result.pointCount++] = points[i];
                }
            }
            if (mode_.bitsPerSymbol == 2) {
                symbol ^= symbol >> 1; // HS-Modem QPSK post-Gray mapping.
            }
            if (auto frame = frames_.push(static_cast<std::uint8_t>(symbol))) {
                lastFrame_ = samples_;
                recentFrames_.push_back(samples_);
                if (frame->type == 2) {
                    lastImageFrame_ = samples_;
                    if (auto image = images_.accept(*frame)) {
                        result.image = std::move(image);
                    }
                }
            }
        }
    }
    if (lastImageFrame_ && samples_ - lastImageFrame_ > 5u * mode_.sampleRate) {
        images_.resetStream();
        lastImageFrame_ = 0;
        result.image.emplace().end = true;
    }
    result.locked = updateFrequency(input, count);
    // On continuous audio, idle noise can pull the symbol tracker out of lock.
    // Give it a fresh acquisition without discarding the tuning or image blocks.
    if (!silent_ && samples_ - std::max(lastFrame_, lastTrackingReset_) >= 2u * mode_.sampleRate) {
        resetTracking();
    }
    return result;
}

bool Receiver::updateFrequency(const float* input, unsigned count)
{
    const double rate = mode_.sampleRate;
    while (!recentFrames_.empty() && samples_ - recentFrames_.front() > 2 * rate) {
        recentFrames_.pop_front();
    }
    const double now = samples_ / rate;
    const double age = (samples_ - lastFrame_) / rate;
    const bool locked = recentFrames_.size() >= 2 && age <= 1;
    if (locked && lockStarted_ < 0) {
        lockStarted_ = now;
    }
    if (!locked) {
        lockStarted_ = -1;
    }
    if (!pilot_.push(input, count)) {
        return locked;
    }

    if (locked) {
        trialStart_ = previousCandidate_ = -1;
        stableEstimates_ = 0;
        const auto pllRate = mode_.pllSampleRate();
        const double residual = nco_crcf_get_frequency(tracker_->nco) * pllRate / radians;
        if (now - lockStarted_ >= 1 && std::isfinite(residual) && std::abs(residual) > .2) {
            const double step = std::clamp(.15 * residual, -.5, .5);
            const double target = std::clamp(center_ + step, 1400 + PilotDetector::min_hz,
                                             1400 + PilotDetector::max_hz);
            nco_crcf_set_frequency(tracker_->nco, radians * (residual - (target - center_)) / pllRate);
            center_ = target;
            nco_crcf_set_frequency(mixer_.get(), radians * center_ / rate);
        }
        return true;
    }
    if (lastFrame_ && age <= 2.5) {
        return false;
    }

    // Try persistent tones. Only valid frames confirm a tuning candidate.
    if (trialStart_ >= 0) {
        if (now - trialStart_ < 5) {
            return false;
        }
        rejected_.emplace_back(trialHz_, now + 15);
        trialStart_ = previousCandidate_ = -1;
        stableEstimates_ = 0;
    }
    rejected_.erase(std::remove_if(rejected_.begin(), rejected_.end(),
        [now](const auto& entry) { return entry.second < now; }), rejected_.end());
    double candidate = -1;
    for (const auto& tone : pilot_.candidates()) {
        if (std::none_of(rejected_.begin(), rejected_.end(),
                [&](const auto& entry) { return std::abs(tone.hz - entry.first) < 4; })) {
            candidate = tone.hz;
            break;
        }
    }
    if (candidate >= 0 && std::abs(candidate - previousCandidate_) < 1.5) {
        ++stableEstimates_;
    } else {
        stableEstimates_ = candidate >= 0 ? 1 : 0;
    }
    previousCandidate_ = candidate;
    if (stableEstimates_ >= 2) {
        const double target = 1400 + candidate;
        trialHz_ = candidate;
        trialStart_ = now;
        stableEstimates_ = 0;
        // Keep symbol timing when the candidate already matches our mixer.
        if (std::abs(target - center_) >= 1.5) {
            center_ = target;
            nco_crcf_set_frequency(mixer_.get(), radians * center_ / rate);
            resetTracking();
            recentFrames_.clear();
        }
    }
    return false;
}

} // namespace kmhsmodem::detail
