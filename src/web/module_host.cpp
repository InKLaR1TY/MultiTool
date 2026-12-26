#include "module_host.h"

#include <objbase.h>

#include <condition_variable>
#include <map>
#include <thread>
#include <utility>
#include <vector>

namespace mt::web {
namespace {

struct Exchange {
    std::mutex mutex;
    void* target = nullptr;
    void (*stop)(void*) = nullptr;
    bool asked = false;
    const std::function<void(Json)>* progress = nullptr;
    Outcome outcome;
    bool answered = false;

    void attach(void* next, void (*action)(void*)) {
        const std::lock_guard lock(mutex);
        target = next;
        stop = action;
        if (asked && stop) stop(target);
    }

    void cancel() {
        const std::lock_guard lock(mutex);
        asked = true;
        if (stop) stop(target);
    }
};

Exchange& exchange(void* context) { return *static_cast<Exchange*>(context); }

void onProgress(void* context, const char* json, std::size_t size) {
    try {
        if (auto data = parseJson({json, size}); data && *exchange(context).progress) (*exchange(context).progress)(std::move(*data));
    } catch (...) {}
}

void onFinish(void* context, const char* json, std::size_t size) {
    auto& state = exchange(context);
    try {
        auto data = parseJson({json, size});
        state.outcome = data ? Outcome{true, std::move(*data), {}, {}} : Outcome{false, {}, "tools.error.answer", {}};
        state.answered = true;
    } catch (...) {}
}

void onFail(void* context, const char* json, std::size_t size) {
    auto& state = exchange(context);
    try {
        const auto data = parseJson({json, size});
        const Json empty;
        const Json& error = data ? *data : empty;
        const auto& key = error["key"].asString();
        state.outcome = {false, {}, key.empty() ? "tools.error.failed" : key, error["detail"].asString()};
        state.answered = true;
    } catch (...) {}
}

void onCancellation(void* context, void* target, void (*stop)(void*)) { exchange(context).attach(target, stop); }

}

std::shared_ptr<const ModuleLibrary> ModuleLibrary::load(const std::filesystem::path& file, std::string* error) {
    const auto fail = [&](std::string detail) {
        if (error) *error = std::move(detail);
        return nullptr;
    };
    if (!file.is_absolute()) return fail("path");
    const auto library = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) return fail(std::to_string(GetLastError()));
    const auto entry = reinterpret_cast<MtModuleEntry>(reinterpret_cast<void*>(GetProcAddress(library, moduleEntry)));
    const auto* table = entry ? entry() : nullptr;
    if (!table || table->version != moduleVersion || !table->has || !table->call) {
        FreeLibrary(library);
        return fail("version");
    }
    return std::shared_ptr<const ModuleLibrary>(new ModuleLibrary(*table));
}

bool ModuleLibrary::has(std::string_view operation) const { return table_.has(operation.data(), operation.size()) != 0; }

Outcome ModuleLibrary::call(std::string_view operation, const Json& input, Windows windows, std::stop_token stop,
    const std::function<void(Json)>& progress) const {
    Exchange state;
    state.progress = &progress;
    const std::stop_callback cancelled(stop, [&state] { state.cancel(); });
    const auto body = dumpJson(input);
    const MtModuleCall call{&state, windows.owner, windows.target, onProgress, onFinish, onFail, onCancellation};
    if (!table_.call(operation.data(), operation.size(), body.data(), body.size(), &call) || !state.answered)
        return {false, {}, "tools.error.failed", {}};
    if (!state.outcome.ok && stop.stop_requested()) state.outcome.key = "tools.error.cancelled";
    return std::move(state.outcome);
}

struct ModuleHost::State {
    std::filesystem::path file;
    Progress progress;
    Finished finished;
    std::mutex mutex, loading, delivery;
    std::condition_variable idle;
    using Key = std::pair<std::uint64_t, std::int64_t>;
    std::map<Key, std::stop_source> calls;
    std::uint64_t page = 0;
    std::shared_ptr<const ModuleLibrary> library;

    std::shared_ptr<const ModuleLibrary> open(std::string& error) {
        const std::lock_guard lock(loading);
        if (!library) library = ModuleLibrary::load(file, &error);
        return library;
    }

    void deliver(const Key& key, const auto& action) {
        const std::lock_guard order(delivery);
        {
            const std::lock_guard lock(mutex);
            if (key.first != page) return;
        }
        action();
    }

    void end(const Key& key, Outcome outcome) {
        {
            const std::lock_guard lock(mutex);
            calls.erase(key);
        }
        deliver(key, [&] { finished(key.second, std::move(outcome)); });
        idle.notify_all();
    }

    Outcome run(const Key& key, const std::string& operation, const Json& input, Windows windows, std::stop_token stop) {
        std::string error;
        const auto loaded = open(error);
        if (!loaded) return {false, {}, "tools.error.module", error};
        return loaded->call(operation, input, windows, std::move(stop), [this, key](Json data) { deliver(key, [&] { progress(key.second, std::move(data)); }); });
    }
};

ModuleHost::ModuleHost(std::filesystem::path file, Progress progress, Finished finished) : state_(std::make_shared<State>()) {
    state_->file = std::move(file);
    state_->progress = std::move(progress);
    state_->finished = std::move(finished);
}

ModuleHost::~ModuleHost() { cancelAll(); }

bool ModuleHost::start(std::int64_t id, std::string operation, Json input, Windows windows) {
    std::stop_token stop;
    State::Key key;
    {
        const std::lock_guard lock(state_->mutex);
        key = {state_->page, id};
        if (state_->calls.size() >= maxCalls || state_->calls.contains(key)) return false;
        stop = state_->calls[key].get_token();
    }
    try {
        std::thread([state = state_, key, operation = std::move(operation), input = std::move(input), windows, stop] {
            const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            Outcome outcome;
            try {
                outcome = state->run(key, operation, input, windows, stop);
            } catch (const std::exception&) {
                outcome = {false, {}, "tools.error.failed", {}};
            }
            if (SUCCEEDED(com)) CoUninitialize();
            try { state->end(key, std::move(outcome)); } catch (const std::exception&) {}
        }).detach();
    } catch (const std::system_error&) {
        const std::lock_guard lock(state_->mutex);
        state_->calls.erase(key);
        return false;
    }
    return true;
}

void ModuleHost::cancel(std::int64_t id) {
    std::stop_source source(std::nostopstate);
    {
        const std::lock_guard lock(state_->mutex);
        if (const auto found = state_->calls.find({state_->page, id}); found != state_->calls.end()) source = found->second;
    }
    source.request_stop();
}

void ModuleHost::cancelAll() {
    std::vector<std::stop_source> sources;
    {
        const std::lock_guard lock(state_->mutex);
        for (const auto& [id, source] : state_->calls) sources.push_back(source);
    }
    for (auto& source : sources) source.request_stop();
}

void ModuleHost::forget() {
    {
        const std::lock_guard order(state_->delivery);
        const std::lock_guard lock(state_->mutex);
        ++state_->page;
    }
    cancelAll();
}

bool ModuleHost::wait(std::chrono::milliseconds limit) {
    std::unique_lock lock(state_->mutex);
    return state_->idle.wait_for(lock, limit, [&] { return state_->calls.empty(); });
}

}
