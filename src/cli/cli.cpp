#include "cli.h"
#include "shared/i18n.h"
#include "shared/strings.h"

#include <iostream>
#include <sstream>

namespace mt {
namespace {

constexpr std::string_view utf8Bom = "\xef\xbb\xbf";
constexpr std::string_view version = MT_VERSION;

struct Invocation {
    std::string action;
    ActionContext context;
    Json params = Json::Object{};
    bool stdinText = false, stdinPassword = false;
    bool json = false;
};

bool addParameter(Invocation& invocation, std::string_view parameter, const ActionInfo* info) {
    const auto equal = parameter.find('=');
    if (equal == 0 || equal == std::string_view::npos) return false;
    const auto key = parameter.substr(0, equal);
    if (invocation.params.find(key)) return false;
    const auto value = parameter.substr(equal + 1);
    if (info) {
        for (const auto& param : info->params) {
            if (param.id != key) continue;
            if (param.type == "int" || param.type == "number" || param.type == "float" ||
                param.type == "double" || param.type == "bool" || param.type == "boolean") {
                auto parsed = parseJson(value);
                const bool valid = parsed && (param.type == "int" ? parsed->isInt() :
                    (param.type == "bool" || param.type == "boolean") ? parsed->isBool() : parsed->isNumber());
                if (!valid) return false;
                invocation.params[key] = std::move(*parsed);
                return true;
            }
            break;
        }
    }
    invocation.params[key] = value;
    return true;
}

std::optional<Invocation> parseInvocation(std::span<const std::wstring_view> args, const ActionRegistry& actions) {
    const bool convert = args.front() == L"convert";
    if (!convert && args.size() < 2) return std::nullopt;

    Invocation invocation;
    invocation.action = convert ? "file.convert" : wideToUtf8(args[1]).value_or("");
    if (invocation.action.empty()) return std::nullopt;
    const auto* info = actions.find(invocation.action);
    bool positionalOnly = false;
    for (std::size_t index = convert ? 1 : 2; index < args.size(); ++index) {
        const auto arg = args[index];
        if (!positionalOnly && arg == L"--") {
            positionalOnly = true;
        } else if (!positionalOnly && arg == L"--json" && !convert) {
            invocation.json = true;
        } else if (!positionalOnly && arg == L"--password-stdin" && !convert) {
            invocation.stdinPassword = true;
        } else if (!positionalOnly && arg == L"--stdin" && !convert) {
            if (invocation.context.kind != ContextKind::None) return std::nullopt;
            invocation.context.kind = ContextKind::Text;
            invocation.stdinText = true;
        } else if (!positionalOnly && arg == L"--text" && !convert) {
            if (invocation.context.kind != ContextKind::None || ++index == args.size()) return std::nullopt;
            auto text = wideToUtf8(args[index]);
            if (!text) return std::nullopt;
            invocation.context.kind = ContextKind::Text;
            invocation.context.text = std::move(*text);
        } else if (!positionalOnly && ((arg == L"--to" && convert) || (arg == L"--param" && !convert))) {
            if (++index == args.size()) return std::nullopt;
            const auto value = wideToUtf8(args[index]);
            if (!value || !addParameter(invocation, convert ? "to=" + *value : *value, info)) return std::nullopt;
        } else {
            if ((!positionalOnly && arg.starts_with(L"--")) || arg.empty() ||
                invocation.context.kind == ContextKind::Text) return std::nullopt;
            invocation.context.kind = ContextKind::Files;
            invocation.context.files.emplace_back(arg);
        }
    }
    if (invocation.action == "file.convert" &&
        (invocation.context.files.empty() || invocation.params["to"].asString().empty())) return std::nullopt;
    return invocation;
}

int finish(const ActionResult& result, bool json, std::ostream& output, std::ostream& errors) {
    if (json) {
        output << dumpJson(Json::Object{{"ok", result.ok}, {"text", result.text},
            {"errorKey", result.errorKey}, {"errorDetail", result.errorDetail}}) << '\n';
    } else if (!result.ok) {
        errors << tr(result.errorKey.empty() ? "cli.error.failure" : result.errorKey);
        if (!result.errorDetail.empty()) errors << " (" << result.errorDetail << ')';
        errors << '\n';
    } else if (!result.text.empty()) {
        output << result.text << '\n';
    }
    return result.ok ? 0 : 1;
}

}

int runCli(std::span<const std::wstring_view> args, const ActionRegistry& actions,
    const std::filesystem::path& data, const StartProcess& start, const CoreRequest& request,
    std::istream& input, std::ostream& output, std::ostream& errors) {
    const auto usage = [&] {
        errors << tr("cli.usage") << '\n';
        return 2;
    };
    if (args.empty()) return usage();
    if (args.front() == L"run" || args.front() == L"convert") {
        auto invocation = parseInvocation(args, actions);
        if (!invocation) return usage();
        ActionResult result;
        try {
            if (invocation->stdinText) {
                std::ostringstream contents;
                contents << input.rdbuf();
                invocation->context.text = std::move(contents).str();
                if (invocation->context.text.starts_with(utf8Bom)) invocation->context.text.erase(0, utf8Bom.size());
                if (input.bad() || contents.bad() || !utf8ToWide(invocation->context.text)) {
                    return finish({false, {}, "cli.error.stdin", {}}, invocation->json, output, errors);
                }
            }
            if (invocation->stdinPassword) {
                std::string password;
                if (invocation->stdinText || !std::getline(input, password) || !utf8ToWide(password))
                    return finish({false, {}, "cli.error.stdin", {}}, invocation->json, output, errors);
                if (password.starts_with(utf8Bom)) password.erase(0, utf8Bom.size());
                if (password.ends_with('\r')) password.pop_back();
                invocation->params["password"] = std::move(password);
            }
            const auto* info = actions.find(invocation->action);
            result = info && info->host == "tools"
                ? openToolWindow(info->id, invocation->context, invocation->params, data, start)
                : info && info->host == "worker" && info->id != "file.convert"
                ? queueJob(info->id, invocation->context, invocation->params, data, start, Completion::Finished)
                : invocation->action == "file.convert"
                ? queueConversion(invocation->context, invocation->params, data, start, Completion::Finished)
                : actions.run(invocation->action, invocation->context, invocation->params);
        } catch (const std::exception&) {
            result = {false, {}, "cli.error.failure", {}};
        }
        return finish(result, invocation->json, output, errors);
    }
    if (args.size() != 1) return usage();
    if (args.front() == L"--help") {
        output << tr("cli.usage") << '\n';
        return 0;
    }
    if (args.front() == L"--version") {
        output << "MultiTool " << version << '\n';
        return 0;
    }
    if (args.front() == L"list") {
        for (const auto* info : actions.forContext({})) output << info->id << '\n';
        if (!actions.find("file.convert")) output << "file.convert\n";
        return 0;
    }
    std::string_view type;
    if (args.front() == L"settings") type = "open_settings";
    else if (args.front() == L"status") type = "status";
    else if (args.front() == L"quit") type = "quit";
    else return usage();
    const auto reply = request(type);
    if (!reply.ok) return finish({false, {}, "cli.error.core", tr(reply.error)}, false, output, errors);
    if (type == "status") output << dumpJson(reply.payload, 2) << '\n';
    return 0;
}

}
