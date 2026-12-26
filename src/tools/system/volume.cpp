#include "audio_devices.h"
#include "volume.h"

#include "shared/win_handle.h"

#include <audiopolicy.h>
#include <endpointvolume.h>

#include <algorithm>
#include <cmath>

namespace mt::system {
namespace {

struct Live {
    SoundSession session;
    ComPtr<ISimpleAudioVolume> volume;
};

ComPtr<IAudioEndpointVolume> masterVolume(IMMDeviceEnumerator* enumerator, std::string* name = nullptr) {
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) throw web::ToolError("volume.none");
    ComPtr<IAudioEndpointVolume> volume;
    check(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(volume.GetAddressOf())), "IAudioEndpointVolume");
    if (name) {
        const auto id = deviceId(device.Get());
        for (const auto& item : audioDevices(enumerator, eRender)) if (item.id == id) *name = item.name;
    }
    return volume;
}

std::vector<Live> liveSessions(IMMDeviceEnumerator* enumerator) {
    std::vector<Live> found;
    for (const auto& device : audioDevices(enumerator, eRender)) {
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> sessions;
        int count = 0;
        if (FAILED(device.device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(manager.GetAddressOf()))) ||
            FAILED(manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&count))) continue;
        for (int i = 0; i < count; ++i) {
            ComPtr<IAudioSessionControl> control;
            ComPtr<IAudioSessionControl2> details;
            Live live;
            AudioSessionState state{};
            if (FAILED(sessions->GetSession(i, &control)) || FAILED(control.As(&details)) || FAILED(control.As(&live.volume)) ||
                FAILED(control->GetState(&state)) || state == AudioSessionStateExpired) continue;
            DWORD process = 0;
            details->GetProcessId(&process);
            auto& session = live.session;
            session.system = details->IsSystemSoundsSession() == S_OK;
            session.active = state == AudioSessionStateActive;
            if (session.system) session.key = "system";
            else {
                const WinHandle handle(process ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process) : nullptr);
                const auto path = handle ? processPath(handle.get()) : std::wstring();
                session.key = path.empty() ? "process:" + std::to_string(process) : narrow(lower(path));
                session.name = programTitle(path);
                if (session.name.empty()) session.name = path.empty() ? std::to_string(process) : narrow(std::filesystem::path(path).stem().native());
            }
            BOOL muted = FALSE;
            if (FAILED(live.volume->GetMasterVolume(&session.volume)) || FAILED(live.volume->GetMute(&muted))) continue;
            session.muted = muted != FALSE;
            found.push_back(std::move(live));
        }
    }
    return found;
}

int percent(float volume) { return static_cast<int>(std::lround(std::clamp(volume, 0.0f, 1.0f) * 100)); }

Json read(const Json&, web::Call&) {
    const auto enumerator = audioEnumerator();
    std::string name;
    const auto master = masterVolume(enumerator.Get(), &name);
    float volume = 0;
    BOOL muted = FALSE;
    check(master->GetMasterVolumeLevelScalar(&volume), "GetMasterVolumeLevelScalar");
    check(master->GetMute(&muted), "GetMute");
    std::vector<SoundSession> sessions;
    for (auto& live : liveSessions(enumerator.Get())) sessions.push_back(std::move(live.session));
    Json::Array items;
    for (const auto& session : groupedSessions(sessions))
        items.emplace_back(Json::Object{{"key", session.key}, {"name", session.name}, {"volume", percent(session.volume)}, {"muted", session.muted}, {"active", session.active}, {"system", session.system}});
    return Json::Object{{"master", Json::Object{{"name", name}, {"volume", percent(volume)}, {"muted", muted != FALSE}}}, {"items", std::move(items)}};
}

Json set(const Json& input, web::Call&) {
    const auto& volume = input["volume"];
    const auto& muted = input["muted"];
    if (!input["key"].isString() || (volume.isNull() == muted.isNull()) || (!volume.isNull() && (!volume.isInt() || volume.asInt() < 0 || volume.asInt() > 100)) ||
        (!muted.isNull() && !muted.isBool())) throw web::ToolError("tools.error.input");
    const auto enumerator = audioEnumerator();
    const auto level = static_cast<float>(volume.asInt()) / 100;
    if (input["key"].asString() == "master") {
        const auto master = masterVolume(enumerator.Get());
        check(muted.isNull() ? master->SetMasterVolumeLevelScalar(level, nullptr) : master->SetMute(muted.asBool(), nullptr), "IAudioEndpointVolume");
        return Json::Object{};
    }
    bool found = false;
    for (const auto& live : liveSessions(enumerator.Get())) {
        if (live.session.key != input["key"].asString()) continue;
        check(muted.isNull() ? live.volume->SetMasterVolume(level, nullptr) : live.volume->SetMute(muted.asBool(), nullptr), "ISimpleAudioVolume");
        found = true;
    }
    if (!found) throw web::ToolError("volume.gone");
    return Json::Object{};
}

}

std::vector<SoundSession> groupedSessions(const std::vector<SoundSession>& sessions) {
    std::vector<SoundSession> groups;
    for (const auto& session : sessions) {
        const auto known = std::ranges::find(groups, session.key, &SoundSession::key);
        if (known == groups.end()) {
            groups.push_back(session);
            continue;
        }
        known->volume = std::max(known->volume, session.volume);
        known->muted = known->muted && session.muted;
        known->active = known->active || session.active;
    }
    std::ranges::stable_sort(groups, [](const SoundSession& a, const SoundSession& b) { return a.system != b.system ? a.system : a.name < b.name; });
    return groups;
}

void addVolume(web::Module& module) {
    module.operations["system.volume.read"] = read;
    module.operations["system.volume.set"] = set;
}

}
