#include "capture_gain.hpp"

#include <stdexcept>

#ifdef KMAUDIO_HAS_LIBPULSE
#include <pulse/pulseaudio.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <utility>
#include <vector>
#endif

namespace kmaudio::detail {

#ifdef KMAUDIO_HAS_LIBPULSE
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

class PulseConnection {
public:
    PulseConnection()
        : loop_(pa_mainloop_new(), pa_mainloop_free),
          context_(loop_ ? pa_context_new(pa_mainloop_get_api(loop_.get()), "KMaudio RX-Pegel")
                         : nullptr, disconnect)
    {
        if (!context_ || pa_context_connect(context_.get(), nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
            throw std::runtime_error("PulseAudio/PipeWire ist nicht erreichbar.");
        }
        waitUntil([this] { return pa_context_get_state(get()) == PA_CONTEXT_READY; });
    }

    pa_context* get() const { return context_.get(); }

    void finish(pa_operation* operation)
    {
        const std::unique_ptr<pa_operation, decltype(&releaseOperation)> running(operation, releaseOperation);
        if (!running) {
            throw std::runtime_error("PulseAudio/PipeWire-Mixerabfrage fehlgeschlagen.");
        }
        waitUntil([operation] { return pa_operation_get_state(operation) != PA_OPERATION_RUNNING; });
        if (pa_operation_get_state(operation) != PA_OPERATION_DONE) {
            throw std::runtime_error("PulseAudio/PipeWire-Mixerabfrage abgebrochen.");
        }
    }

private:
    static void disconnect(pa_context* context)
    {
        if (PA_CONTEXT_IS_GOOD(pa_context_get_state(context))) {
            pa_context_disconnect(context);
        }
        pa_context_unref(context);
    }

    static void releaseOperation(pa_operation* operation)
    {
        if (pa_operation_get_state(operation) == PA_OPERATION_RUNNING) {
            pa_operation_cancel(operation);
        }
        pa_operation_unref(operation);
    }

    template<class Predicate>
    void waitUntil(Predicate complete)
    {
        while (!complete()) {
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline_ - Clock::now());
            if (left.count() <= 0 || !PA_CONTEXT_IS_GOOD(pa_context_get_state(get())) ||
                pa_mainloop_prepare(loop_.get(), static_cast<int>(left.count())) < 0 ||
                pa_mainloop_poll(loop_.get()) < 0 || pa_mainloop_dispatch(loop_.get()) < 0) {
                throw std::runtime_error("Keine Antwort vom PulseAudio/PipeWire-Mixer.");
            }
        }
    }

    const Clock::time_point deadline_ = Clock::now() + 800ms;
    std::unique_ptr<pa_mainloop, decltype(&pa_mainloop_free)> loop_;
    std::unique_ptr<pa_context, decltype(&disconnect)> context_;
};

struct SourceLookup {
    std::string pid;
    std::vector<uint32_t> clients;
    uint32_t source = PA_INVALID_INDEX;
    bool ambiguous = false;

    bool owns(const pa_proplist* properties) const
    {
        const auto* process = properties ? pa_proplist_gets(properties, PA_PROP_APPLICATION_PROCESS_ID)
                                         : nullptr;
        return process && pid == process;
    }

    static void addClient(pa_context*, const pa_client_info* info, int end, void* data)
    {
        auto& lookup = *static_cast<SourceLookup*>(data);
        if (!end && info && lookup.owns(info->proplist)) {
            lookup.clients.push_back(info->index);
        }
    }

    static void findSource(pa_context*, const pa_source_output_info* info, int end, void* data)
    {
        auto& lookup = *static_cast<SourceLookup*>(data);
        if (end || !info || info->source == PA_INVALID_INDEX) {
            return;
        }
        if (lookup.owns(info->proplist) ||
            std::find(lookup.clients.cbegin(), lookup.clients.cend(), info->client) != lookup.clients.cend()) {
            lookup.ambiguous |= lookup.source != PA_INVALID_INDEX && lookup.source != info->source;
            lookup.source = info->source;
        }
    }
};

struct SourceGain {
    pa_cvolume volume{};
    std::string description;

    static void read(pa_context*, const pa_source_info* info, int end, void* data)
    {
        if (!end && info) {
            auto& gain = *static_cast<SourceGain*>(data);
            gain.volume = info->volume;
            gain.description = info->description ? info->description : info->name ? info->name : "";
        }
    }
};

SourceGain readGain(PulseConnection& connection, uint32_t index)
{
    SourceGain gain;
    connection.finish(pa_context_get_source_info_by_index(connection.get(), index, SourceGain::read, &gain));
    if (!pa_cvolume_valid(&gain.volume)) {
        throw std::runtime_error("Das aktive Aufnahmegerät hat keinen lesbaren Systempegel.");
    }
    return gain;
}

} // namespace

CaptureGain systemCaptureGain(const std::string&, std::int64_t process, std::optional<int> percent)
{
    PulseConnection connection;
    SourceLookup lookup{std::to_string(process), {}};
    connection.finish(pa_context_get_client_info_list(connection.get(), SourceLookup::addClient, &lookup));
    connection.finish(pa_context_get_source_output_info_list(connection.get(), SourceLookup::findSource, &lookup));
    if (lookup.source == PA_INVALID_INDEX || lookup.ambiguous) {
        throw std::runtime_error("Das aktive Aufnahmegerät ist im Systemmixer nicht eindeutig verfügbar.");
    }

    auto gain = readGain(connection, lookup.source);
    if (percent) {
        const auto value = pa_volume_t(std::clamp(*percent, 0, 100) * PA_VOLUME_NORM / 100);
        pa_cvolume_scale(&gain.volume, value);
        bool accepted = false;
        const auto success = [](pa_context*, int ok, void* data) { *static_cast<bool*>(data) = ok; };
        connection.finish(pa_context_set_source_volume_by_index(connection.get(), lookup.source,
                                                                  &gain.volume, success, &accepted));
        if (!accepted) {
            throw std::runtime_error("Der Systemmixer konnte den Aufnahmepegel nicht setzen.");
        }
        gain = readGain(connection, lookup.source);
    }
    const auto value = std::uint64_t(pa_cvolume_max(&gain.volume));
    const auto actual = (value * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM;
    return {static_cast<int>(actual), std::move(gain.description)};
}

#else

CaptureGain systemCaptureGain(const std::string&, std::int64_t, std::optional<int>)
{
    throw std::runtime_error("Die Systempegelsteuerung ist in diesem Build nicht verfügbar.");
}

#endif

} // namespace kmaudio::detail
