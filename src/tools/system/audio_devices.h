#pragma once

#include "common.h"

#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <string>
#include <vector>

namespace mt::system {

using Microsoft::WRL::ComPtr;

struct AudioDevice {
    ComPtr<IMMDevice> device;
    std::wstring id;
    std::string name;
};

ComPtr<IMMDeviceEnumerator> audioEnumerator();
std::wstring deviceId(IMMDevice* device);
std::wstring defaultDevice(IMMDeviceEnumerator* enumerator, EDataFlow flow, ERole role);
std::vector<AudioDevice> audioDevices(IMMDeviceEnumerator* enumerator, EDataFlow flow);

}
