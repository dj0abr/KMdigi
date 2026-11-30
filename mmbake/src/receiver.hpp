// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frame_decoder.hpp"
#include "pilot_afc.h"
#include "symboltracker.h"

#include <KMaudio/AudioProtocol.hpp>
#include <KMmmbake/MmBakeProtocol.hpp>

#include <deque>
#include <memory>
#include <type_traits>
#include <vector>

namespace kmmmbake::detail {

struct ReceiveBlock {
    std::vector<ReceivedFrame> frames;
    std::array<liquid_float_complex, wire::maxConstellationPoints> points;
    unsigned pointCount = 0;
    bool locked = false;
};

class Receiver {
public:
    Receiver();
    void resetStream();
    // One UDP datagram carries at most 50 ms of PCM. Decode in 100 ms blocks.
    std::optional<ReceiveBlock> push(const std::uint8_t* pcm, std::size_t samples);

private:
    void resetTracking();
    bool updateFrequency(const float* input, unsigned count);
    ReceiveBlock process(const float* input, unsigned count);

    FrameDecoder frames_;
    PilotDetector pilot_;
    std::unique_ptr<std::remove_pointer_t<msresamp_rrrf>, decltype(&msresamp_rrrf_destroy)> resampler_;
    std::unique_ptr<std::remove_pointer_t<nco_crcf>, decltype(&nco_crcf_destroy)> mixer_;
    std::unique_ptr<std::remove_pointer_t<firdecim_crcf>, decltype(&firdecim_crcf_destroy)> decimator_;
    std::unique_ptr<SYMTRACK, decltype(&km_symtrack_cccf_destroy)> tracker_;
    static constexpr unsigned inputBlock = kmaudio::wire::sampleRate / 10;
    std::array<float, inputBlock> pcm_{};
    unsigned pcmUsed_ = 0;
    static constexpr unsigned preDecimation = 5;
    std::array<liquid_float_complex, preDecimation> group_{};
    unsigned pending_ = 0;
    std::uint64_t samples_ = 0;
    std::uint64_t lastFrame_ = 0;
    std::uint64_t lastTrackingReset_ = 0;
    std::deque<std::uint64_t> recentFrames_;
    bool silent_ = false;
    double center_ = 1500;
    double trialStart_ = -1;
    double trialHz_ = 0;
    double previousCandidate_ = -1;
    double lockStarted_ = -1;
    int stableEstimates_ = 0;
    std::vector<std::pair<double, double>> rejected_;
};

} // namespace kmmmbake::detail
