#include "capture_gain.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace kmaudio::detail {
namespace {

void check(HRESULT result, const char* operation)
{
    if (FAILED(result)) {
        throw std::runtime_error(operation);
    }
}

class ComSession {
public:
    ComSession() : result_(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
        if (result_ != RPC_E_CHANGED_MODE) {
            check(result_, "WASAPI-Audiomixer konnte nicht initialisiert werden.");
        }
    }

    ~ComSession()
    {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }

private:
    HRESULT result_;
};

struct Release {
    void operator()(IUnknown* value) const { value->Release(); }
};

template<class T>
using ComPtr = std::unique_ptr<T, Release>;

std::string friendlyName(IMMDevice& device)
{
    IPropertyStore* store = nullptr;
    if (FAILED(device.OpenPropertyStore(STGM_READ, &store))) {
        return {};
    }
    const ComPtr<IPropertyStore> properties(store);
    PROPVARIANT value{};
    std::string name;
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) &&
        value.vt == VT_LPWSTR && value.pwszVal) {
        const int length = WideCharToMultiByte(CP_UTF8, 0, value.pwszVal, -1, nullptr, 0, nullptr, nullptr);
        if (length > 1) {
            name.resize(static_cast<std::size_t>(length));
            if (WideCharToMultiByte(CP_UTF8, 0, value.pwszVal, -1, name.data(), length, nullptr, nullptr)) {
                name.pop_back();
            } else {
                name.clear();
            }
        }
    }
    PropVariantClear(&value);
    return name;
}

ComPtr<IMMDevice> findCapture(IMMDeviceEnumerator& enumerator, const std::string& name)
{
    if (name.empty()) {
        IMMDevice* device = nullptr;
        check(enumerator.GetDefaultAudioEndpoint(eCapture, eConsole, &device),
              "Das Windows-Standardaufnahmegerät ist nicht verfügbar.");
        return ComPtr<IMMDevice>(device);
    }

    IMMDeviceCollection* collection = nullptr;
    check(enumerator.EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection),
          "Windows-Aufnahmegeräte konnten nicht gelesen werden.");
    const ComPtr<IMMDeviceCollection> devices(collection);
    UINT count = 0;
    check(devices->GetCount(&count), "Windows-Aufnahmegeräte konnten nicht gezählt werden.");
    ComPtr<IMMDevice> match;
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* endpoint = nullptr;
        if (SUCCEEDED(devices->Item(i, &endpoint))) {
            ComPtr<IMMDevice> candidate(endpoint);
            if (friendlyName(*candidate) == name) {
                if (match) {
                    throw std::runtime_error("Das Windows-Aufnahmegerät ist nicht eindeutig.");
                }
                match = std::move(candidate);
            }
        }
    }
    if (!match) {
        throw std::runtime_error("Das Windows-Aufnahmegerät ist nicht verfügbar.");
    }
    return match;
}

} // namespace

CaptureGain systemCaptureGain(const std::string& device, std::int64_t, std::optional<int> percent)
{
    const ComSession com;
    IMMDeviceEnumerator* service = nullptr;
    check(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&service)),
          "Windows-Audiomixer konnte nicht geöffnet werden.");
    const ComPtr<IMMDeviceEnumerator> enumerator(service);
    const auto capture = findCapture(*enumerator, device);
    IAudioEndpointVolume* endpoint = nullptr;
    check(capture->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                            reinterpret_cast<void**>(&endpoint)),
          "Das Windows-Aufnahmegerät stellt keinen Systempegel bereit.");
    const ComPtr<IAudioEndpointVolume> volume(endpoint);
    if (percent) {
        check(volume->SetMasterVolumeLevelScalar(std::clamp(*percent, 0, 100) / 100.0f, nullptr),
              "Der Windows-Aufnahmepegel konnte nicht gesetzt werden.");
    }
    float level = 0;
    check(volume->GetMasterVolumeLevelScalar(&level), "Der Windows-Aufnahmepegel konnte nicht gelesen werden.");
    return {int(std::lround(level * 100)), friendlyName(*capture)};
}

} // namespace kmaudio::detail
