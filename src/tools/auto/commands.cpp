#include "items.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <array>

namespace mt::automation {
namespace {

std::wstring found(const wchar_t* name) {
    std::array<wchar_t, 32768> path{};
    const auto size = SearchPathW(nullptr, name, nullptr, static_cast<DWORD>(path.size()), path.data(), nullptr);
    std::wstring result = size && size < path.size() ? std::wstring(path.data(), size) : std::wstring{};
    return result.find(L"\\WindowsApps\\") == result.npos ? result : std::wstring{};
}

std::string utf8(std::wstring_view text) { return wideToUtf8(text).value_or(""); }

struct Script {
    std::wstring_view extension;
    const wchar_t* program;
    std::vector<std::string> before;
};

const std::vector<Script>& scripts() {
    static const std::vector<Script> list{
        {L".ps1", L"powershell.exe", {"-NoProfile", "-ExecutionPolicy", "Bypass", "-File"}},
        {L".py", L"python.exe", {}}, {L".pyw", L"pythonw.exe", {}}, {L".js", L"node.exe", {}}, {L".mjs", L"node.exe", {}},
        {L".jar", L"java.exe", {"-jar"}}, {L".sh", L"bash.exe", {}}, {L".vbs", L"cscript.exe", {"//Nologo"}}};
    return list;
}

}

void addCommandHelp(web::Module& module) {
    module.operations["auto.commands.suggest"] = [](const Json& input, web::Call&) -> Json {
        const auto path = pathField(input, "path");
        for (const auto& script : scripts()) {
            if (!equalsIgnoreCase(path.extension().native(), script.extension)) continue;
            const auto program = found(script.program);
            if (program.empty()) throw web::ToolError("automation.error.interpreter", utf8(script.program));
            Json::Array arguments;
            for (const auto& argument : script.before) arguments.emplace_back(argument);
            arguments.emplace_back(utf8(path.native()));
            return Json::Object{{"program", utf8(program)}, {"arguments", std::move(arguments)}, {"title", utf8(path.stem().native())}};
        }
        return Json::Object{{"program", utf8(path.native())}, {"arguments", Json::Array{}}, {"title", utf8(path.stem().native())}};
    };
    module.operations["auto.commands.try"] = [](const Json& input, web::Call& call) -> Json {
        const auto command = single("commands", input["item"]).commands.front();
        const auto context = sampleContext(input, command.accepts, call);
        if (command.accepts == ContextKind::Files && context.files.empty()) throw web::ToolError("tools.error.input");
        auto shown = command;
        if (!shown.window && shown.result == CommandResult::None) shown.result = CommandResult::Copy;
        auto done = runCommand(shown, context);
        if (!done.ok) fail(done);
        return Json::Object{{"text", std::move(done.text)}, {"window", command.window}};
    };
}

}
