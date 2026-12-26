#pragma once

#include "json.h"
#include "module_abi.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>

namespace mt::web {

struct Windows {
    HWND owner = nullptr;
    HWND target = nullptr;
};

struct Outcome {
    bool ok = false;
    Json data;
    std::string key, detail;
};

class ModuleLibrary {
public:
    static std::shared_ptr<const ModuleLibrary> load(const std::filesystem::path& file, std::string* error = nullptr);

    bool has(std::string_view operation) const;
    Outcome call(std::string_view operation, const Json& input, Windows windows, std::stop_token stop,
        const std::function<void(Json)>& progress) const;

private:
    explicit ModuleLibrary(const MtModule& table) : table_(table) {}

    const MtModule& table_;
};

class ModuleHost {
public:
    using Progress = std::function<void(std::int64_t id, Json data)>;
    using Finished = std::function<void(std::int64_t id, Outcome outcome)>;

    ModuleHost(std::filesystem::path file, Progress progress, Finished finished);
    ~ModuleHost();
    ModuleHost(const ModuleHost&) = delete;
    ModuleHost& operator=(const ModuleHost&) = delete;

    bool start(std::int64_t id, std::string operation, Json input, Windows windows);
    void cancel(std::int64_t id);
    void cancelAll();
    void forget();
    bool wait(std::chrono::milliseconds limit);

private:
    struct State;

    std::shared_ptr<State> state_;
};

inline constexpr std::size_t maxCalls = 16;

}
