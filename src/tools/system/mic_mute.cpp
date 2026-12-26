#include "audio_devices.h"
#include "switches.h"

#include "shared/paths.h"

#include <endpointvolume.h>

#include <algorithm>

namespace mt::system {
namespace {

using Ids = std::vector<std::string>;

Ids readIds(const std::filesystem::path& memory) {
    Ids ids;
    const auto text = readFile(memory);
    const auto saved = text ? parseJson(*text) : std::nullopt;
    if (saved) for (const auto& id : saved->asArray()) if (id.isString()) ids.push_back(id.asString());
    return ids;
}

void writeIds(const std::filesystem::path& memory, const Ids& ids) {
    Json::Array list;
    for (const auto& id : ids) list.emplace_back(id);
    if (!writeFileAtomic(memory, dumpJson(list))) throw web::ToolError("tools.error.io");
}

bool has(const Ids& ids, const std::string& id) { return std::ranges::find(ids, id) != ids.end(); }

Microphone microphone(const AudioDevice& device) {
    ComPtr<IAudioEndpointVolume> volume;
    BOOL off = FALSE;
    check(device.device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(volume.GetAddressOf())), "IAudioEndpointVolume");
    check(volume->GetMute(&off), "GetMute");
    return {narrow(device.id), off != FALSE, [volume](bool mute) {
        BOOL now = FALSE;
        check(volume->SetMute(mute, nullptr), "SetMute");
        check(volume->GetMute(&now), "GetMute");
        if ((now != FALSE) != mute) throw web::ToolError("tools.mic.refused");
    }, [volume] {
        BOOL now = FALSE;
        check(volume->GetMute(&now), "GetMute");
        return now != FALSE;
    }};
}

}

bool switchMicrophones(const std::vector<Microphone>& devices, const std::filesystem::path& memory) {
    if (devices.empty()) throw web::ToolError("tools.mic.none");
    const bool mute = std::ranges::any_of(devices, [](const Microphone& device) { return !device.muted; });
    const auto before = readIds(memory);
    std::vector<const Microphone*> wanted;
    for (const auto& device : devices) if (mute ? !device.muted : has(before, device.id)) wanted.push_back(&device);
    if (wanted.empty()) throw web::ToolError("tools.mic.others");
    Ids after;
    for (const auto& id : before) {
        const auto device = std::ranges::find(devices, id, &Microphone::id);
        if (device == devices.end() || (mute && device->muted)) after.push_back(id);
    }
    if (mute) for (const auto* device : wanted) after.push_back(device->id);
    if (mute) writeIds(memory, after);
    std::size_t done = 0;
    try {
        for (; done < wanted.size(); ++done) wanted[done]->set(mute);
    } catch (...) {
        auto kept = before;
        bool restored = true;
        for (std::size_t i = 0; i <= done; ++i) {
            try { wanted[i]->set(!mute); } catch (const std::exception&) {}
            bool back = false;
            try { back = wanted[i]->now() != mute; } catch (const std::exception&) {}
            if (back) continue;
            restored = false;
            if (mute && !has(kept, wanted[i]->id)) kept.push_back(wanted[i]->id);
        }
        if (mute) writeIds(memory, kept);
        if (!restored) throw web::ToolError("tools.mic.partly");
        throw;
    }
    if (!mute) writeIds(memory, after);
    return mute;
}

void addMicMute(web::Module& module) {
    module.operations["system.mic_mute.run"] = [](const Json&, web::Call&) -> Json {
        const auto enumerator = audioEnumerator();
        std::vector<Microphone> devices;
        for (const auto& device : audioDevices(enumerator.Get(), eCapture)) devices.push_back(microphone(device));
        return Json::Object{{"message", switchMicrophones(devices, dataDir() / L"undo" / L"microphones.json") ? "tools.mic.off" : "tools.mic.on"}};
    };
}

}
