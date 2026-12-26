#include "audio_devices.h"

#include <functiondiscoverykeys_devpkey.h>

namespace mt::system {

ComPtr<IMMDeviceEnumerator> audioEnumerator() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)), "MMDeviceEnumerator");
    return enumerator;
}

std::wstring deviceId(IMMDevice* device) {
    LPWSTR value = nullptr;
    if (!device || FAILED(device->GetId(&value))) return {};
    std::wstring id(value);
    CoTaskMemFree(value);
    return id;
}

std::wstring defaultDevice(IMMDeviceEnumerator* enumerator, EDataFlow flow, ERole role) {
    ComPtr<IMMDevice> device;
    return SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, role, &device)) ? deviceId(device.Get()) : std::wstring();
}

std::vector<AudioDevice> audioDevices(IMMDeviceEnumerator* enumerator, EDataFlow flow) {
    ComPtr<IMMDeviceCollection> collection;
    check(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection), "EnumAudioEndpoints");
    UINT count = 0;
    check(collection->GetCount(&count), "GetCount");
    std::vector<AudioDevice> devices;
    for (UINT i = 0; i < count; ++i) {
        AudioDevice item;
        if (FAILED(collection->Item(i, &item.device))) continue;
        item.id = deviceId(item.device.Get());
        ComPtr<IPropertyStore> store;
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(item.device->OpenPropertyStore(STGM_READ, &store)) && SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
            item.name = narrow(value.pwszVal);
        PropVariantClear(&value);
        if (!item.id.empty()) devices.push_back(std::move(item));
    }
    return devices;
}

}
