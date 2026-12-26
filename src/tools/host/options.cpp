#include "options.h"
#include "shared/elevated.h"
#include "shared/strings.h"

#include <charconv>

namespace mt::tools {
namespace {

constexpr std::size_t maxFiles = 100000;

std::optional<HWND> windowHandle(std::wstring_view text) {
    const auto digits = wideToUtf8(text);
    UINT_PTR value = 0;
    if (!digits || digits->empty()) return std::nullopt;
    const auto [end, error] = std::from_chars(digits->data(), digits->data() + digits->size(), value);
    if (error != std::errc{} || end != digits->data() + digits->size()) return std::nullopt;
    return reinterpret_cast<HWND>(value);
}

}

std::optional<Options> readOptions(std::span<const std::wstring_view> args) {
    if (args.size() == 1 && args[0] == L"--alarm") return Options{Mode::Alarm};
    if (args.size() == 2 && args[0] == L"--elevated") {
        if (!elevatedChannel(args[1])) return std::nullopt;
        Options options;
        options.mode = Mode::Elevated;
        options.channel = args[1];
        return options;
    }
    if (args.size() < 2 || args.size() % 2 || (args[0] != L"--tool" && args[0] != L"--run")) return std::nullopt;
    Options options;
    options.mode = args[0] == L"--run" ? Mode::Run : Mode::Window;
    const auto id = wideToUtf8(args[1]);
    options.tool = id ? findToolWindow(*id) : nullptr;
    if (!options.tool) return std::nullopt;
    bool window = false;
    for (std::size_t i = 2; i < args.size(); i += 2) {
        if (args[i] == L"--job" && options.job.empty() && !args[i + 1].empty() && options.mode == Mode::Window) options.job = args[i + 1];
        else if (args[i] == L"--window" && !std::exchange(window, true)) {
            const auto handle = windowHandle(args[i + 1]);
            if (!handle) return std::nullopt;
            options.window = *handle;
        } else return std::nullopt;
    }
    return options;
}

std::optional<Task> readTask(const Json& job) {
    if (!job.isObject()) return std::nullopt;
    for (const auto& [key, value] : job.asObject()) if (key != "files" && key != "text" && key != "params") return std::nullopt;
    const auto& files = job["files"];
    const auto& text = job["text"];
    const auto& params = job["params"];
    if ((!files.isNull() && !files.isArray()) || (!text.isNull() && !text.isString()) || (!params.isNull() && !params.isObject()) ||
        files.asArray().size() > maxFiles) return std::nullopt;
    Task task;
    for (const auto& file : files.asArray()) {
        const auto name = utf8ToWide(file.asString());
        if (!name || name->empty() || name->find(L'\0') != name->npos || !std::filesystem::path(*name).is_absolute()) return std::nullopt;
        task.files.push_back(*name);
    }
    task.text = text.asString();
    if (params.isObject()) task.params = params;
    return task;
}

}
