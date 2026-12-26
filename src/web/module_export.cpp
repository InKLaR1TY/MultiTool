#include "module_export.h"

#include <new>

namespace mt::web {
namespace {

void send(void (*target)(void*, const char*, std::size_t), void* context, const Json& data) {
    const auto text = dumpJson(data);
    target(context, text.data(), text.size());
}

void refuse(const MtModuleCall& call, std::string_view key, std::string_view detail = {}) {
    send(call.fail, call.context, Json::Object{{"key", key}, {"detail", detail}});
}

class Cancellation {
public:
    explicit Cancellation(const MtModuleCall& call) : call_(call) {
        call_.cancellation(call_.context, &source_, [](void* target) { static_cast<std::stop_source*>(target)->request_stop(); });
    }
    ~Cancellation() { call_.cancellation(call_.context, nullptr, nullptr); }
    Cancellation(const Cancellation&) = delete;
    Cancellation& operator=(const Cancellation&) = delete;

    std::stop_token token() const { return source_.get_token(); }

private:
    const MtModuleCall& call_;
    std::stop_source source_;
};

void execute(const Operation& operation, std::string_view input, const MtModuleCall& call) {
    std::string problem;
    const auto data = parseJson(input, &problem);
    if (!data) return refuse(call, "tools.error.input", problem);
    const Cancellation cancellation(call);
    Call context{cancellation.token(), [&call](const Json& value) { send(call.progress, call.context, value); }, call.window, call.target};
    send(call.finish, call.context, operation(*data, context));
}

}

int hasOperation(const Module& module, const char* name, std::size_t size) {
    return module.operations.contains(std::string_view(name, size));
}

int callOperation(const Module& module, const char* name, std::size_t nameSize, const char* input, std::size_t inputSize,
    const MtModuleCall* call) {
    if (!name || !input || !call) return 0;
    try {
        try {
            const auto found = module.operations.find(std::string_view(name, nameSize));
            if (found == module.operations.end()) refuse(*call, "tools.error.unknown", std::string_view(name, nameSize));
            else execute(found->second, {input, inputSize}, *call);
        } catch (const ToolError& error) {
            refuse(*call, error.key, error.detail);
        } catch (const std::bad_alloc&) {
            refuse(*call, "tools.error.memory");
        } catch (const std::exception& error) {
            refuse(*call, "tools.error.failed", error.what());
        }
    } catch (...) {
        return 0;
    }
    return 1;
}

}
