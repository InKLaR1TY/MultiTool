#include "audio_devices.h"

#include <algorithm>
#include <array>

namespace mt::system {
namespace {

struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) PolicyConfig : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, INT, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, INT, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR device, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

constexpr CLSID policyClient{0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};

Json list(IMMDeviceEnumerator* enumerator, EDataFlow flow) {
    const auto main = defaultDevice(enumerator, flow, eConsole), calls = defaultDevice(enumerator, flow, eCommunications);
    Json::Array items;
    for (const auto& device : audioDevices(enumerator, flow))
        items.emplace_back(Json::Object{{"id", narrow(device.id)}, {"name", device.name}, {"main", device.id == main}, {"calls", device.id == calls}});
    return items;
}

Json state(IMMDeviceEnumerator* enumerator) { return Json::Object{{"output", list(enumerator, eRender)}, {"input", list(enumerator, eCapture)}}; }

Json choose(const Json& input, web::Call&) {
    const auto id = textOf(input, "id", 512);
    if (!input["main"].isBool() || !input["calls"].isBool()) throw web::ToolError("tools.error.input");
    const auto enumerator = audioEnumerator();
    const auto known = [&](EDataFlow flow) { return std::ranges::any_of(audioDevices(enumerator.Get(), flow), [&](const AudioDevice& device) { return device.id == id; }); };
    if (!known(eRender) && !known(eCapture)) throw web::ToolError("audio.gone");
    ComPtr<PolicyConfig> policy;
    if (FAILED(CoCreateInstance(policyClient, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy)))) throw web::ToolError("audio.unsupported");
    if (input["main"].asBool()) for (const auto role : {eConsole, eMultimedia}) check(policy->SetDefaultEndpoint(id.c_str(), role), "SetDefaultEndpoint");
    if (input["calls"].asBool()) check(policy->SetDefaultEndpoint(id.c_str(), eCommunications), "SetDefaultEndpoint");
    return state(enumerator.Get());
}

}

void addAudio(web::Module& module) {
    module.operations["system.audio.list"] = [](const Json&, web::Call&) { return state(audioEnumerator().Get()); };
    module.operations["system.audio.choose"] = choose;
}

}
