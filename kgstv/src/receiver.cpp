#include "receiver.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <deque>
#include <limits>
#include <stdexcept>
#include <utility>

#include <liquid/liquid.h>

namespace kmkgstv::detail {
namespace {

using Complex = std::complex<float>;
using Sample = std::uint64_t;
constexpr double pi = 3.14159265358979323846;
constexpr std::size_t samplesPerSymbol = KgstvInterface::sampleRate / baud;
constexpr std::size_t bufferSize = 1u << 17;
constexpr std::size_t frameHeaderSamples = (syncWord.size() + codedHeaderSize) * samplesPerSymbol;
constexpr std::uint64_t syncMask = (std::uint64_t{1} << syncWord.size()) - 1;

constexpr std::uint64_t syncValue()
{
    std::uint64_t value = 0;
    for (const char bit : syncWord) {
        value = (value << 1) | static_cast<unsigned>(bit == '1');
    }
    return value;
}

constexpr auto sync = syncValue();

constexpr bool matchesSync(std::uint64_t difference)
{
    // Reject as soon as the seventh wrong bit is found.
    for (int error = 0; difference != 0; ++error) {
        if (error == 6) {
            return false;
        }
        difference &= difference - 1;
    }
    return true;
}

struct Candidate {
    Sample start;
    float score;
};

struct Attempt {
    Sample start;
    Header header;
    Bits headerBits;
};

struct SyncGroup {
    std::vector<Candidate> candidates;
    std::vector<Attempt> attempts;
    bool prepared = false;
};

const auto tones = [] {
    std::array<std::array<Complex, samplesPerSymbol>, 4> result{};
    for (unsigned tone = 0; tone < result.size(); ++tone) {
        for (unsigned n = 0; n < samplesPerSymbol; ++n) {
            const auto phase = -2 * pi * (1200 + 200 * tone) * n / KgstvInterface::sampleRate;
            result[tone][n] = std::polar(1.f, static_cast<float>(phase));
        }
    }
    return result;
}();

} // namespace

class Receiver::Impl {
public:
    explicit Impl(FrameSink sink)
        : sink_(std::move(sink)), analytic_(bufferSize), soft_(bufferSize),
          hilbert_(firhilbf_create(25, 65.f))
    {
        if (!hilbert_) {
            throw std::runtime_error("Could not create LiquidDSP Hilbert filter");
        }
    }

    ~Impl() { firhilbf_destroy(hilbert_); }

    void reset()
    {
        seen_ = 0;
        coveredUntil_ = 0;
        lanes_.fill(0);
        candidates_.clear();
        groups_.clear();
        firhilbf_reset(hilbert_);
    }

    void push(const std::uint8_t* pcm, std::size_t bytes)
    {
        for (std::size_t i = 0; i + 1 < bytes; i += 2) {
            const int wire = pcm[i] + (static_cast<int>(pcm[i + 1]) << 8);
            const int sample = wire < 32768 ? wire : wire - 65536;
            Complex analytic;
            firhilbf_r2c_execute(hilbert_, sample / 32768.f, &analytic);
            analytic_[index(seen_++)] = analytic;
            if (seen_ >= samplesPerSymbol) {
                inspect(seen_ - samplesPerSymbol);
            }
        }
        drain();
    }

private:
    static std::size_t index(Sample sample)
    {
        return static_cast<std::size_t>(sample & (bufferSize - 1));
    }

    Complex correlate(Sample start, unsigned tone) const
    {
        Complex sum{};
        for (unsigned n = 0; n < samplesPerSymbol; ++n) {
            sum += analytic_[index(start + n)] * tones[tone][n];
        }
        return sum;
    }

    void finishGroup()
    {
        groups_.push_back({std::move(candidates_), {}, false});
        candidates_.clear();
    }

    void inspect(Sample position)
    {
        const float low = std::norm(correlate(position, 0));
        const float high = std::norm(correlate(position, 3));
        const float soft = (high - low) / (high + low + 1.e-18f);
        soft_[index(position)] = soft;

        if (!candidates_.empty() && position - candidates_.back().start >
                (syncWord.size() - 1) * samplesPerSymbol + samplesPerSymbol) {
            finishGroup();
        }

        auto& lane = lanes_[position % samplesPerSymbol];
        lane = ((lane << 1) | static_cast<unsigned>(soft > 0)) & syncMask;
        constexpr auto syncHistory = (syncWord.size() - 1) * samplesPerSymbol;
        if (position < syncHistory || !matchesSync(lane ^ sync)) {
            return;
        }
        const auto start = position - syncHistory;
        if (start + samplesPerSymbol < coveredUntil_) {
            return;
        }
        if (!candidates_.empty() && start - candidates_.front().start > 2 * samplesPerSymbol) {
            finishGroup();
        }
        float score = 0;
        for (std::size_t n = 0; n < syncWord.size(); ++n) {
            const auto symbol = soft_[index(start + n * samplesPerSymbol)];
            score += syncWord[n] == '1' ? symbol : -symbol;
        }
        candidates_.push_back({start, score});
    }

    SoftBits readMsk(Sample start, std::size_t count) const
    {
        SoftBits result(count);
        for (std::size_t i = 0; i < count; ++i) {
            result[i] = soft_[index(start + i * samplesPerSymbol)];
        }
        return result;
    }

    void prepare(SyncGroup& group)
    {
        std::stable_sort(group.candidates.begin(), group.candidates.end(),
                         [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
        for (const auto& candidate : group.candidates) {
            auto encoded = readMsk(candidate.start + syncWord.size() * samplesPerSymbol, codedHeaderSize);
            dewhiten(encoded);
            auto headerBits = convolutionDecode(encoded);
            if (const auto header = parseHeader(headerBits)) {
                group.attempts.push_back({candidate.start, *header, std::move(headerBits)});
            }
        }
        group.prepared = true;
    }

    std::optional<Bits> payload(SoftBits received, const Header& header) const
    {
        dewhiten(received);
        Bits decoded;
        if (header.convolution) {
            decoded = convolutionDecode(received);
        } else {
            decoded.resize(received.size());
            std::transform(received.begin(), received.end(), decoded.begin(),
                           [](float value) { return static_cast<std::uint8_t>(value > 0); });
        }
        if (!checkCrc(decoded)) {
            return std::nullopt;
        }
        decoded.resize(header.payloadSize);
        return decoded;
    }

    using HeaderCarrier = std::array<Complex, syncWord.size() + codedHeaderSize>;

    // Once the header is CRC-checked its transmitted tones provide a known carrier
    // reference. Taking phase differences removes its arbitrary starting phase.
    HeaderCarrier headerCarrier(const Attempt& attempt) const
    {
        HeaderCarrier carrier{};
        float sign = 1.f;
        auto position = attempt.start;
        std::size_t n = 0;
        for (const auto bit : wireHeader(attempt.headerBits)) {
            carrier[n++] = sign * correlate(position, bit ? 3 : 0);
            position += samplesPerSymbol;
            // At 1200 baud the high MSK tone accumulates 1.5 cycles per symbol.
            if (bit) {
                sign = -sign;
            }
        }
        for (auto& sample : carrier) {
            sample *= sign; // Reference the carrier to the end of the known symbols.
        }
        return carrier;
    }

    static double phaseAdvance(const HeaderCarrier& carrier)
    {
        const auto angleAtLag = [&carrier](std::size_t lag) {
            Complex sum{};
            for (std::size_t n = lag; n < carrier.size(); ++n) {
                sum += std::conj(carrier[n - lag]) * carrier[n];
            }
            return static_cast<double>(std::arg(sum));
        };
        constexpr int shortLag = 5;
        constexpr int longLag = 32;
        const auto coarse = angleAtLag(shortLag) / shortLag;
        const auto fine = angleAtLag(longLag);
        const auto cycles = std::round((coarse * longLag - fine) / (2 * pi));
        const auto step = (fine + 2 * pi * cycles) / longLag;
        // The short lag is unambiguous within 120 Hz. Allow margin for noisy headers.
        return std::abs(step) < 2 * pi * 100 / baud ? step : 0.;
    }

    std::optional<Bits> readFsk4(const Attempt& attempt, Sample start) const
    {
        const auto carrier = headerCarrier(attempt);
        const auto step = phaseAdvance(carrier);
        if (std::abs(step) > 2 * pi * 0.8 / baud) {
            if (auto result = readFsk4WithOffset(attempt, start, carrier, step)) {
                return result;
            }
        }
        return readFsk4WithOffset(attempt, start, carrier, 0.);
    }

    std::optional<Bits> readFsk4WithOffset(const Attempt& attempt, Sample start,
                                         const HeaderCarrier& carrier, double step) const
    {
        constexpr int states = 6;
        constexpr int symbols = 4;
        const auto count = attempt.header.payloadSymbols();
        const auto rotationStep = std::polar(1.f, static_cast<float>(-step));
        auto rotation = std::polar(1.f, static_cast<float>(step * carrier.size()));
        Complex sum{};
        for (const auto sample : carrier) {
            sum += rotation * sample;
            rotation *= rotationStep;
        }
        const auto phase = std::arg(sum);

        auto shiftedTones = tones;
        for (auto& tone : shiftedTones) {
            for (unsigned n = 0; n < samplesPerSymbol; ++n) {
                tone[n] *= std::polar(1.f, static_cast<float>(-step * n / samplesPerSymbol));
            }
        }
        rotation = {1.f, 0.f};
        std::vector<std::array<Complex, symbols>> correlations(count);
        for (std::size_t n = 0; n < count; ++n) {
            for (unsigned tone = 0; tone < symbols; ++tone) {
                Complex correlation{};
                for (unsigned i = 0; i < samplesPerSymbol; ++i) {
                    correlation += shiftedTones[tone][i] *
                        analytic_[index(start + n * samplesPerSymbol + i)];
                }
                correlations[n][tone] = correlation * rotation;
            }
            rotation *= rotationStep;
        }

        for (double adjustment : {0., -pi / 12, pi / 12, -pi / 6, pi / 6}) {
            std::array<Complex, states> rotations{};
            for (int i = 0; i < states; ++i) {
                rotations[i] = std::polar(1.f, static_cast<float>(-phase - adjustment - i * pi / 3));
            }
            std::array<float, states> metrics{}, next{};
            std::vector<std::array<std::uint8_t, states>> trace(count);
            for (std::size_t n = 0; n < count; ++n) {
                for (int dest = 0; dest < states; ++dest) {
                    float best = -std::numeric_limits<float>::infinity();
                    for (int symbol = 0; symbol < symbols; ++symbol) {
                        const int prior = (dest - symbol + states) % states;
                        const auto correlation = (correlations[n][symbol] * rotations[prior]).real();
                        const auto score = metrics[prior] + correlation;
                        if (score > best) {
                            best = score;
                            trace[n][dest] = static_cast<std::uint8_t>(symbol);
                        }
                    }
                    next[dest] = best;
                }
                metrics = next;
            }

            SoftBits received(2 * count);
            auto state = static_cast<int>(std::max_element(metrics.begin(), metrics.end()) - metrics.begin());
            for (auto n = count; n-- > 0;) {
                const auto symbol = trace[n][state];
                received[2 * n] = symbol & 2 ? 1.f : -1.f;
                received[2 * n + 1] = symbol & 1 ? 1.f : -1.f;
                state = (state - symbol + states) % states;
            }
            received.resize(attempt.header.codedPayloadSize());
            if (auto result = payload(std::move(received), attempt.header)) {
                return result;
            }
        }
        return std::nullopt;
    }

    void drain()
    {
        while (!groups_.empty()) {
            auto& group = groups_.front();
            if (!group.prepared) {
                if (group.candidates.back().start + frameHeaderSamples > seen_) {
                    break;
                }
                if (group.candidates.back().start + samplesPerSymbol < coveredUntil_) {
                    groups_.pop_front();
                    continue;
                }
                prepare(group);
            }

            bool waiting = false;
            for (const auto& attempt : group.attempts) {
                const auto start = attempt.start + frameHeaderSamples;
                const auto end = start + attempt.header.payloadSymbols() * samplesPerSymbol;
                if (end > seen_) {
                    waiting = true;
                    break;
                }
                if (!attempt.header.hasPayload()) {
                    coveredUntil_ = end;
                    sink_(attempt.header, {});
                    break;
                }
                auto received = attempt.header.mode == Mode::msk
                    ? payload(readMsk(start, attempt.header.codedPayloadSize()), attempt.header)
                    : readFsk4(attempt, start);
                if (received) {
                    coveredUntil_ = end;
                    sink_(attempt.header, *received);
                    break;
                }
            }
            if (waiting) {
                break;
            }
            groups_.pop_front();
        }
    }

    FrameSink sink_;
    std::vector<Complex> analytic_;
    std::vector<float> soft_;
    firhilbf hilbert_;
    Sample seen_ = 0;
    Sample coveredUntil_ = 0;
    std::array<std::uint64_t, samplesPerSymbol> lanes_{};
    std::vector<Candidate> candidates_;
    std::deque<SyncGroup> groups_;
};

Receiver::Receiver(FrameSink sink) : impl_(std::make_unique<Impl>(std::move(sink))) {}
Receiver::~Receiver() = default;

void Receiver::push(const std::uint8_t* pcm, std::size_t bytes) { impl_->push(pcm, bytes); }
void Receiver::reset() { impl_->reset(); }

} // namespace kmkgstv::detail
