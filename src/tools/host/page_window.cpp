#include "page_window.h"
#include "dialogs.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/strings.h"

namespace mt::tools {
namespace {

constexpr UINT messagesReady = web::Window::firstMessage;
constexpr UINT pageSettled = web::Window::firstMessage + 1;
constexpr UINT_PTR storeTimer = web::Window::firstTimer;
constexpr UINT storeLimit = 5000;
constexpr UINT sessionLimit = 2000;
constexpr std::chrono::milliseconds stopLimit{5000};

web::WindowOptions options(const ToolInfo& tool) {
    web::WindowOptions result;
    result.className = windowClass(tool.id);
    result.folder = L"tools-ui";
    result.profile = L"tools-webview";
    result.placement = L"tool-windows/" + utf8ToWide(tool.id).value_or(L"") + L".json";
    result.titleKey = "action." + std::string(tool.id);
    result.errorPrefix = "tools.error.";
    result.size = {860, 620};
    result.smallest = {480, 360};
    result.sharedBrowser = true;
    return result;
}

Json paths(const std::vector<std::wstring>& files) {
    Json::Array list;
    for (const auto& file : files) if (auto name = wideToUtf8(file)) list.emplace_back(std::move(*name));
    return list;
}

}

std::wstring windowClass(std::string_view tool) { return L"MultiTool.Tool." + utf8ToWide(tool).value_or(L""); }

struct ToolWindow::Outbox {
    std::mutex mutex;
    std::vector<Json> messages;
    HWND window = nullptr;

    void add(Json message) {
        const std::lock_guard lock(mutex);
        messages.push_back(std::move(message));
        if (messages.size() == 1 && window) PostMessageW(window, messagesReady, 0, 0);
    }
};

ToolWindow::ToolWindow(const ToolInfo& tool, Task task, HWND target, Settings settings)
    : Window(options(tool)), tool_(tool), task_(std::move(task)), target_(target), settings_(std::move(settings)), outbox_(std::make_shared<Outbox>()),
      host_(executableDir() / L"modules" / toolLibrary(tool.id),
          [outbox = outbox_](std::int64_t id, Json data) {
              outbox->add(Json::Object{{"event", "progress"}, {"id", id}, {"data", std::move(data)}});
          },
          [outbox = outbox_](std::int64_t id, web::Outcome outcome) {
              outbox->add(outcome.ok ? success(id, std::move(outcome.data)) : failure(id, outcome.key, outcome.detail));
          }),
      engines_(executableDir() / L"modules" / toolLibrary("media.download"),
          [outbox = outbox_](std::int64_t id, Json data) {
              outbox->add(Json::Object{{"event", "progress"}, {"id", id}, {"data", std::move(data)}});
          },
          [outbox = outbox_](std::int64_t id, web::Outcome outcome) {
              outbox->add(outcome.ok ? success(id, std::move(outcome.data)) : failure(id, outcome.key, outcome.detail));
          }) {}

ToolWindow::~ToolWindow() = default;

bool ToolWindow::finish() {
    host_.cancelAll();
    engines_.cancelAll();
    const auto end = std::chrono::steady_clock::now() + stopLimit;
    const bool stopped = host_.wait(stopLimit);
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
    return engines_.wait(left) && stopped;
}

bool ToolWindow::mayClose() {
    if (leave_ == Leave::Agreed || (leave_ == Leave::Idle && !unsaved_)) return true;
    if (leave_ == Leave::Idle) {
        leave_ = Leave::Storing;
        askToStore();
        SetTimer(window(), storeTimer, storeLimit, nullptr);
    }
    return false;
}

void ToolWindow::askToStore() { post(Json::Object{{"event", "storing"}}); }

void ToolWindow::setUnsaved(bool unsaved, bool settled) {
    unsaved_ = unsaved;
    if (settled && leave_ == Leave::Storing) PostMessageW(window(), pageSettled, 0, 0);
}

void ToolWindow::decide() {
    KillTimer(window(), storeTimer);
    if (leave_ != Leave::Storing) return;
    if (unsaved_) {
        leave_ = Leave::Asking;
        if (MessageBoxW(window(), web::text("tools.unsaved").c_str(), title().c_str(), MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) {
            leave_ = Leave::Idle;
            return;
        }
    }
    leave_ = Leave::Agreed;
    PostMessageW(window(), WM_CLOSE, 0, 0);
}

void ToolWindow::endSession() {
    if (closing()) return;
    askToStore();
    const auto start = GetTickCount64();
    for (ULONGLONG spent = 0; unsaved_ && spent < sessionLimit; spent = GetTickCount64() - start) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(sessionLimit - spent), QS_ALLINPUT);
        MSG message{};
        while (unsaved_ && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }
}

void ToolWindow::leaving() { host_.cancelAll(); engines_.cancelAll(); }

void ToolWindow::reloading() {
    unsaved_ = false;
    host_.forget();
    engines_.forget();
    const std::lock_guard lock(outbox_->mutex);
    outbox_->messages.clear();
}

bool ToolWindow::handle(UINT message, WPARAM wParam, LPARAM) {
    if (message == WM_ERASEBKGND) {
        RECT area{};
        const auto color = theme().surface;
        const auto canvas = reinterpret_cast<HDC>(wParam);
        GetClientRect(window(), &area);
        SetDCBrushColor(canvas, RGB((color >> 16) & 255, (color >> 8) & 255, color & 255));
        FillRect(canvas, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        return true;
    }
    if (message == pageSettled || (message == WM_TIMER && wParam == storeTimer)) {
        decide();
        return true;
    }
    if (message == WM_ENDSESSION && wParam && unsaved_) {
        endSession();
        return true;
    }
    if (message == WM_NCCREATE) outbox_->window = window();
    if (message == messagesReady) {
        deliver();
        return true;
    }
    return false;
}

void ToolWindow::deliver() {
    std::vector<Json> messages;
    {
        const std::lock_guard lock(outbox_->mutex);
        messages.swap(outbox_->messages);
    }
    for (const auto& message : messages) post(message);
}

Json ToolWindow::state() const {
    const auto& root = settings_.root;
    return Json::Object{
        {"tool", tool_.id}, {"files", paths(task_.files)}, {"text", task_.text}, {"params", task_.params}, {"saved", readState(tool_.id)},
        {"settings", Json::Object{{"language", uiLanguage(root["language"].asString())}, {"theme", root["theme"]}}}
    };
}

Json ToolWindow::answer(const Request& request, const std::vector<std::filesystem::path>& dropped) {
    const auto& [id, method, payload] = request;
    if (method == "getState") return success(id, state());
    if (method == "readState") return success(id, readState(tool_.id));
    if (method == "writeState") {
        std::string error;
        return writeState(tool_.id, payload["state"], &error) ? success(id) : failure(id, error);
    }
    if (method == "setUnsaved") {
        setUnsaved(payload["unsaved"].asBool(), payload["settled"].asBool());
        return success(id);
    }
    if (method == "copy") return copyText(window(), payload["text"].asString(), payload["secret"].asBool()) ? success(id) : failure(id, "tools.error.clipboard");
    if (method == "chooseFiles") return success(id, Json::Object{{"files", paths(chooseFiles(window(), payload, false))}});
    if (method == "chooseSave") {
        auto files = paths(chooseFiles(window(), payload, true));
        for (const auto& file : files.asArray()) chosen_.insert(file.asString());
        return success(id, Json::Object{{"files", std::move(files)}});
    }
    if (method == "showFile") return showFile(utf8ToWide(payload["path"].asString()).value_or(L"")) ? success(id) : failure(id, "tools.error.path");
    if (method == "dropFiles") {
        Json::Array files;
        for (const auto& file : dropped) if (auto name = wideToUtf8(file.native())) files.emplace_back(std::move(*name));
        return success(id, Json::Object{{"files", std::move(files)}});
    }
    if (method == "cancel") {
        host_.cancel(payload["call"].asInt());
        engines_.cancel(payload["call"].asInt());
        return success(id);
    }
    return failure(id, "tools.error.request");
}

void ToolWindow::receive(std::string_view message, const std::vector<std::filesystem::path>& dropped) {
    auto request = decode(message);
    if (!request) {
        if (const auto id = messageId(message)) post(failure(*id, message.size() > maxMessage ? "tools.error.too_large" : "tools.error.request"));
        return;
    }
    if (request->method == "call") {
        const auto& operation = request->payload["operation"].asString();
        if (closing()) post(failure(request->id, "tools.error.cancelled"));
        else if (!allowedOperation(tool_.id, operation)) post(failure(request->id, "tools.error.unknown", operation));
        else if (!allowedSave(operation, request->payload["input"], chosen_)) post(failure(request->id, "tools.error.request", operation));
        else {
            auto& handler = sharedEngineOperation(operation) ? engines_ : host_;
            if (!handler.start(request->id, operation, std::move(request->payload["input"]), {window(), target_}))
                post(failure(request->id, "tools.error.busy"));
        }
        return;
    }
    try {
        post(answer(*request, dropped));
    } catch (const std::exception& error) {
        post(failure(request->id, "tools.error.failed", error.what()));
    }
}

}
