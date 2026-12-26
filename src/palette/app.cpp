#include "app.h"
#include "startup.h"

#include "engines/engines.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/job_file.h"
#include "shared/log.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"
#include "shared/tool_launch.h"

#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdio>
#include <future>
#include <thread>

namespace mt::palette {
namespace {

using namespace std::chrono_literals;

constexpr UINT postMessage = WM_APP + 3;
constexpr std::string_view missingPipe = "pipe.transport (2)";
constexpr std::size_t pipeLimit = pipeMaxFrame - 4096;
constexpr UINT_PTR expiryTimer = 1, signTimer = 2;
constexpr UINT signDelay = 300;
constexpr auto readBudget = 3000ms, openGrace = 25ms;

double processAge() {
    FILETIME created{}, exited{}, kernel{}, user{}, now{};
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimePreciseAsFileTime(&now);
    const auto ticks = [](FILETIME time) { return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    return static_cast<double>(ticks(now) - ticks(created)) / 10000.0;
}

bool openClipboard(HWND owner) {
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (OpenClipboard(owner)) return true;
        Sleep(10);
    }
    return false;
}

std::string startWorker(const Json& job) {
    const auto file = writeJobFile(job);
    if (file.empty()) return "palette.error.launch";
    if (launchProcess(executableDir() / L"mt-worker.exe", {L"--job", file.native()})) return {};
    DeleteFileW(file.c_str());
    return "palette.error.launch";
}


}

bool copyText(HWND owner, std::string_view text) {
    const auto value = utf8ToWide(text);
    if (!value) return false;
    const auto size = (value->size() + 1) * sizeof(wchar_t);
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    if (auto* target = GlobalLock(memory)) {
        std::memcpy(target, value->c_str(), size);
        GlobalUnlock(memory);
        if (openClipboard(owner)) {
            const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (copied) return true;
        }
    }
    GlobalFree(memory);
    return false;
}

std::optional<std::string> clipboardText(HWND owner) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !openClipboard(owner)) return std::nullopt;
    std::optional<std::string> result;
    if (const auto memory = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* data = static_cast<const wchar_t*>(GlobalLock(memory))) {
            result = wideToUtf8({data, wcsnlen(data, GlobalSize(memory) / sizeof(wchar_t))});
            GlobalUnlock(memory);
        }
    }
    CloseClipboard();
    if (result && result->empty()) result.reset();
    return result;
}

std::wstring previewText(std::string_view text) {
    auto value = wide(text);
    std::ranges::replace_if(value, [](wchar_t c) { return c < L' '; }, L' ');
    if (value.size() > 40) {
        const std::size_t length = value[39] >= 0xD800 && value[39] <= 0xDBFF ? 39 : 40;
        value = value.substr(0, length) + L"…";
    }
    return value;
}

Dispatcher::Dispatcher() { create(0, WS_POPUP, L"MultiTool.PaletteDispatch"); }

void Dispatcher::post(std::function<void()> work) {
    auto owned = std::make_unique<std::function<void()>>(std::move(work));
    if (PostMessageW(handle(), postMessage, 0, reinterpret_cast<LPARAM>(owned.get()))) (void)owned.release();
}

void Dispatcher::background(std::function<std::function<void()>()> work) {
    std::thread([this, work = std::move(work)] {
        const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto next = work();
        if (SUCCEEDED(apartment)) CoUninitialize();
        post(std::move(next));
    }).detach();
}

void Dispatcher::after(UINT_PTR timer, UINT milliseconds, std::function<void()> work) {
    timers_[timer] = std::move(work);
    SetTimer(handle(), timer, milliseconds, nullptr);
}

void Dispatcher::stop(UINT_PTR timer) {
    KillTimer(handle(), timer);
    timers_.erase(timer);
}

LRESULT Dispatcher::message(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == postMessage) {
        const std::unique_ptr<std::function<void()>> work(reinterpret_cast<std::function<void()>*>(lParam));
        if (*work) (*work)();
        return 0;
    }
    if (message == WM_TIMER) {
        const auto found = timers_.find(wParam);
        if (found == timers_.end()) return 0;
        const auto work = std::move(found->second);
        stop(wParam);
        work();
        return 0;
    }
    return Window::message(message, wParam, lParam);
}

App::App(Options options, Settings settings) : options_(std::move(options)), settings_(std::move(settings)) {
    if (options_.point) point_ = *options_.point;
    else GetCursorPos(&point_);
    events_.run = [this](MenuNode node) { dispatcher_.post([this, node = std::move(node)] { choose(node); }); };
    events_.type = [this](wchar_t c) {
        dispatcher_.post([this, c] { type(c); });
    };
    events_.copy = [this](std::string text) {
        dispatcher_.post([this, text = std::move(text)] {
            leaveMenu(true);
            copy(text);
        });
    };
    events_.control = [this](WPARAM command, LPARAM point) { control(command, point); };
    events_.closed = [this] { quit(); };
    if (options_.measure) {
        events_.shown = [this] {
            char line[64]{};
            const int length = std::snprintf(line, sizeof(line), "first_frame_ms=%.1f context=%s\n", processAge(),
                model_->loading() ? "pending" : "ready");
            DWORD written = 0;
            WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, static_cast<DWORD>(length), &written, nullptr);
            quit();
        };
    }
}

void App::quit(int code) { PostQuitMessage(code); }

POINT App::cursor() const {
    POINT point{};
    return GetCursorPos(&point) ? point : point_;
}

void App::gather(std::optional<std::vector<std::wstring>> files) {
    if (options_.tray) {
        std::thread([this, state = gathered_] {
            const auto reply = pipeRequest("status", Json::Object{}, 2000ms);
            {
                const std::lock_guard lock(state->mutex);
                state->status = CoreStatus{reply.payload["paused"].asBool(), reply.payload["activeJobs"].asInt()};
                state->changed.notify_all();
            }
            dispatcher_.post([this] { arrived(); });
        }).detach();
        const std::lock_guard lock(gathered_->mutex);
        gathered_->context = ActionContext{};
        return;
    }
    std::thread([this, state = gathered_, session = session_.get(), files = std::move(files),
        ffmpeg = wide(settings_.root["engines"]["ffmpeg"].asString())]() mutable {
        ActionContext context;
        bool unanswered = false;
        std::string reason;
        if (files) {
            context.kind = ContextKind::Files;
            context.files = std::move(*files);
        } else {
            const auto started = std::chrono::steady_clock::now();
            context = session->read(readBudget);
            reason = session->contextError();
            unanswered = context.kind == ContextKind::None && std::chrono::steady_clock::now() - started >= readBudget;
        }
        const auto paths = context.files;
        {
            const std::lock_guard lock(state->mutex);
            state->context = std::move(context);
            state->unanswered = unanswered;
            state->contextError = std::move(reason);
            state->changed.notify_all();
        }
        dispatcher_.post([this] { arrived(); });
        if (paths.empty()) return;
        std::vector<std::string> modules{"ffmpeg", "pdfium", "qpdf", "imagemagick", "7zip-extra"}, absent;
        const auto present = availableEngines(modules);
        for (auto& id : modules) if (!present.contains(id)) absent.push_back(std::move(id));
        auto targets = findTargets(paths, ffmpeg);
        targets.absentModules = std::move(absent);
        {
            const std::lock_guard lock(state->mutex);
            state->targets = std::move(targets);
            state->changed.notify_all();
        }
        dispatcher_.post([this] { arrived(); });
    }).detach();
}

void App::collect(std::chrono::milliseconds wait) {
    {
        std::unique_lock lock(gathered_->mutex);
        gathered_->changed.wait_for(lock, wait, [&] {
            return gathered_->context && (!options_.tray || gathered_->status) &&
                (gathered_->context->kind != ContextKind::Files || gathered_->targets);
        });
    }
    absorb();
}

void App::absorb() {
    const std::lock_guard lock(gathered_->mutex);
    if (gathered_->context && model_->contextPending) model_->context = *gathered_->context;
    if (gathered_->status) model_->status = *gathered_->status;
    if (gathered_->targets) model_->targets = *gathered_->targets;
    model_->contextPending = !gathered_->context;
    model_->statusPending = model_->tray && !gathered_->status;
    model_->targetsPending = model_->context.kind == ContextKind::Files && !gathered_->targets;
    model_->unanswered = gathered_->unanswered;
    model_->contextError = gathered_->contextError;
}

void App::arrived() {
    absorb();
    if (menu_ && menu_->opened()) menu_->update(model_->menu(model_->tray));
    if (!waiting_ || model_->contextPending) return;
    const auto next = std::exchange(waiting_, {});
    stopSign();
    next();
}

void App::startSign() {
    dispatcher_.after(signTimer, signDelay, [this] {
        if (!result_) toast(label("palette.progress"), {}, ToastKind::Progress);
    });
}

void App::stopSign() {
    dispatcher_.stop(signTimer);
    if (toast_ && toast_->progress()) toast_.reset();
}

void App::work(std::function<std::function<void()>()> task) {
    startSign();
    dispatcher_.background([this, task = std::move(task)]() -> std::function<void()> {
        return [this, next = task()] {
            stopSign();
            next();
        };
    });
}

int App::run() {
    auto canvas = std::async(std::launch::async, [] { return std::make_unique<Canvas>(); });
    std::optional<std::vector<std::wstring>> files;
    if (!options_.files.empty()) {
        files = takeFiles(options_.files);
        if (!files) options_.action.clear();
    }
    const bool broken = !options_.files.empty() && !files;
    const bool headless = !options_.action.empty() || broken;
    if (!headless) {
        if (options_.style == MenuStyle::Radial) menu_ = std::make_unique<RadialWindow>(events_, options_.hold, !options_.measure);
        else menu_ = std::make_unique<PanelWindow>(events_, options_.style, options_.hold, !options_.measure);
    }
    if (menu_ && options_.hold) {
        const auto& button = settings_.root["gesture"]["button"].asString();
        menu_->guard(coreProcess(), button == "x1" ? VK_XBUTTON1 : button == "x2" ? VK_XBUTTON2 : VK_MBUTTON);
    }
    session_ = std::make_unique<PlatformSession>(options_.window, point_, settings_.root["text"]["exclude"]);
    gatheredAt_ = std::chrono::steady_clock::now();
    if (!broken) gather(std::move(files));
    theme_ = systemContrast(settings_.theme());
    model_ = std::make_unique<Model>(std::move(settings_));
    model_->tray = options_.tray;
    model_->contextPending = !broken;
    model_->process = session_->process();
    canvas_ = canvas.get();
    if (broken) fail("palette.error.files");
    else if (headless) {
        absorb();
        execute({options_.action, model_->parameters(options_.action), std::nullopt}, true);
    } else {
        menu_->attach(*canvas_, *model_, theme_);
        if (options_.prewarm) dispatcher_.after(expiryTimer, 5000, [this] { quit(); });
        else show();
    }
    MSG message{};
    BOOL received = 0;
    while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    for (const Window* window : {static_cast<const Window*>(menu_.get()), static_cast<const Window*>(result_.get()),
        static_cast<const Window*>(toast_.get())}) {
        if (window) ShowWindow(window->handle(), SW_HIDE);
    }
    finishSession();
    return received < 0 ? 1 : static_cast<int>(message.wParam);
}

void App::finishSession() {
    shown_ = true;
    waiting_ = {};
    auto finished = std::async(std::launch::async, [this] { session_->finish(); });
    pumpUntil([&] { return finished.wait_for(0ms) == std::future_status::ready; });
    finished.get();
}

void pumpUntil(const std::function<bool()>& done) {
    while (!done()) {
        MsgWaitForMultipleObjectsEx(0, nullptr, 20, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }
}

void App::show() {
    if (shown_) return;
    shown_ = true;
    dispatcher_.stop(expiryTimer);
    collect(std::max(0ms, openGrace - std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - gatheredAt_)));
    auto root = model_->menu(options_.tray);
    if (auto* radial = dynamic_cast<RadialWindow*>(menu_.get())) radial->open(std::move(root), point_);
    else static_cast<PanelWindow*>(menu_.get())->open(std::move(root), point_, PanelWindow::Placement::Cursor);
}

void App::openPanel(MenuStyle style, POINT anchor, PanelWindow::Placement placement, std::wstring query) {
    auto panel = std::make_unique<PanelWindow>(events_, style, false, true);
    panel->attach(*canvas_, *model_, theme_);
    auto& next = *panel;
    retired_ = std::exchange(menu_, std::move(panel));
    handOver(retired_.get(), next, [&] { next.open(model_->menu(model_->tray), anchor, placement, std::move(query)); });
    retired_.reset();
}

void handOver(MenuWindow* previous, PanelWindow& next, const std::function<void()>& open) {
    if (previous) previous->retire();
    open();
    if (!previous) return;
    next.takeKeys(previous->handle());
    previous->hide();
}

void App::type(wchar_t character) {
    if (auto* panel = dynamic_cast<PanelWindow*>(menu_.get()); panel && panel->searches()) panel->append({&character, 1});
    else openPanel(MenuStyle::List, menu_->anchor(), PanelWindow::Placement::Morph, std::wstring(1, character));
}

void App::control(WPARAM message, LPARAM point) {
    const auto command = static_cast<std::uint32_t>(message);
    if (command == 0) show();
    else if (command == 1 && menu_ && shown_) {
        menu_->release({GET_X_LPARAM(point), GET_Y_LPARAM(point)}, releaseTime(message, GetTickCount64()));
    }
    else if (command == 2) {
        if (menu_ && menu_->opened()) menu_->cancel();
        else if (!shown_) quit();
    }
}

void App::leaveMenu(bool restore) {
    if (!menu_) return;
    if (restore && GetForegroundWindow() == menu_->handle()) session_->restoreFocus();
    menu_->hide();
}

void App::choose(const MenuNode& node) {
    auto call = model_->invocation(node);
    if (call.action == "palette.calc") {
        openPanel(MenuStyle::List, menu_->anchor(), PanelWindow::Placement::Morph, L"=");
        return;
    }
    if (call.action == "tray.actions") {
        model_->tray = false;
        auto root = model_->menu(false);
        if (auto* radial = dynamic_cast<RadialWindow*>(menu_.get())) radial->open(std::move(root), menu_->anchor(), true);
        else openPanel(parseStyle(model_->settings.root["menu"]["styleTray"].asString()), menu_->anchor(), PanelWindow::Placement::Cursor, {});
        return;
    }
    leaveMenu(!call.action.starts_with("app."));
    execute(std::move(call), false);
}

void App::execute(Invocation call, bool hotkey) {
    if (call.action == "palette.input") {
        input(std::move(call));
        return;
    }
    if (call.action.starts_with("app.")) {
        command(call.action);
        return;
    }
    const auto* info = model_->actions.find(call.action);
    if (!info || !model_->enabled(call.action)) {
        fail("error.action.unknown");
        return;
    }
    if (model_->contextPending && needsContext(*info, call, hotkey)) {
        waiting_ = [this, call = std::move(call), hotkey] { execute(call, hotkey); };
        startSign();
        return;
    }
    if (!model_->record(call.action).empty()) logEvent("palette.recent", GetLastError());
    if (call.action == "file.convert") {
        if (call.params["to"].asString().empty()) fail("error.action.params");
        else queue(call.action, call.params);
        return;
    }
    if (info->host == "worker") {
        if (info->ui == "form" || options_.ask) ask(*info, std::move(call.params));
        else queue(call.action, call.params);
        return;
    }
    if (isToolAction(call.action)) {
        if (call.action == "clip.pause" || call.action == "system.awake" || call.action == "text.autolayout") return command(call.action, call.params);
        const auto target = toolTarget(call.action, model_->context, options_.window);
        const auto process = launchTool(call.action, call.params, GetCurrentProcessId(), nullptr, target);
        if (!process) return fail("palette.error.launch");
        session_->restoreFocus();
        return quit();
    }
    auto context = model_->context;
    if (call.text) {
        context.kind = ContextKind::Text;
        context.text = *call.text;
    }
    if (const auto required = requiredParameter(*info); required && call.params[required->id].asString().empty()) {
        manual(call.action, context.text);
        return;
    }
    if (info->result == "replace" && !call.text && (hotkey || session_->hasTarget() || context.kind == ContextKind::Text)) {
        replace(*info, std::move(call.params), hotkey);
        return;
    }
    if (info->accepts == ContextKind::Text && context.kind != ContextKind::Text) {
        if (hotkey) fail("error.action.context");
        else manual(call.action, {});
        return;
    }
    work([this, info, context = std::move(context), params = std::move(call.params)] {
        auto outcome = model_->actions.run(info->id, context, params);
        return [this, info, outcome = std::move(outcome)] { present(*info, outcome); };
    });
}

bool App::needsContext(const ActionInfo& info, const Invocation& call, bool hotkey) const {
    if (const auto* tool = findToolWindow(info.id)) return tool->context != ContextKind::None;
    if (call.text || info.accepts == ContextKind::None) return false;
    const auto required = requiredParameter(info);
    const bool asks = required && call.params[required->id].asString().empty();
    return asks || info.result != "replace" || !(hotkey || session_->hasTarget());
}

void App::replace(const ActionInfo& info, Json params, bool hotkey) {
    std::optional<std::string> pasted;
    if (info.id == "text.plain_paste") {
        pasted = clipboardText(dispatcher_.handle());
        if (!pasted) {
            fail("palette.error.clipboard_empty");
            return;
        }
    }
    work([this, &info, params = std::move(params), pasted = std::move(pasted), hotkey] {
        const auto failure = std::make_shared<ActionResult>();
        failure->ok = true;
        auto outcome = session_->replace([this, &info, params, pasted, failure](std::string text) -> std::optional<std::string> {
            if (pasted) return pasted;
            ActionContext context;
            context.kind = ContextKind::Text;
            context.text = std::move(text);
            auto converted = model_->actions.run(info.id, context, params);
            if (converted.ok) return std::move(converted.text);
            *failure = std::move(converted);
            return std::nullopt;
        }, info.id == "text.layout" ? ReplaceMode::LayoutFix : pasted ? ReplaceMode::Insert : ReplaceMode::Selection);
        if (outcome.ok) {
            dispatcher_.post([this, notice = outcome.errorKey] {
                stopSign();
                replacing_ = true;
                if (!notice.empty()) toast(label(notice), {}, ToastKind::Warning);
            });
            session_->finish();
        }
        return [this, &info, failure, outcome = std::move(outcome), hotkey] {
            if (!failure->ok) present(info, *failure);
            else if (outcome.ok) {
                replacing_ = false;
                if (!notified_) quit();
            }
            else if (!outcome.text.empty()) {
                ResultRequest request;
                request.action = info.id;
                request.text = outcome.text;
                request.notice = label(outcome.errorKey);
                result(std::move(request));
            } else if (outcome.errorKey == "error.platform.no_selection" && !hotkey && info.id != "text.plain_paste") {
                manual(info.id, model_->context.text);
            } else {
                fail(outcome.errorKey);
            }
        };
    });
}

void App::present(const ActionInfo& info, ActionResult outcome) {
    ResultRequest request;
    request.action = info.id;
    if (!outcome.ok) {
        request.errorKey = outcome.errorKey.empty() ? "palette.error.launch" : outcome.errorKey;
        request.errorDetail = outcome.errorDetail;
        result(std::move(request));
    } else if (info.result == "copy") {
        copy(std::move(outcome.text));
    } else if (info.result == "none") {
        if (outcome.text.starts_with("https://") || outcome.text.starts_with("http://")) {
            const auto address = wide(outcome.text);
            const auto status = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            if (status <= 32) {
                fail("palette.error.launch");
                return;
            }
        }
        quit();
    } else {
        request.text = std::move(outcome.text);
        result(std::move(request));
    }
}

std::optional<Json::Array> App::contextFiles() {
    Json::Array files;
    for (const auto& file : model_->context.files) {
        if (const auto path = wideToUtf8(file)) files.emplace_back(*path);
    }
    if (!files.empty() && files.size() == model_->context.files.size()) return files;
    const auto reason = session_->contextError();
    fail(reason.empty() ? "error.action.context" : reason);
    return std::nullopt;
}

void App::ask(const ActionInfo& info, Json params) {
    const auto required = requiredParameter(info);
    if (!required || !contextFiles()) return;
    if (menu_) menu_->hide();
    AskView view;
    MenuNode node;
    node.action = node.id = node.icon = info.id;
    node.titleKey = "action." + info.id;
    view.action = model_->display(node);
    view.files = model_->context.files.size() == 1 ? std::filesystem::path(model_->context.files.front()).filename().native() : model_->contextLine();
    view.label = label("tool.ask." + info.id);
    view.hint = label("tool.hint." + info.id);
    view.run = label("tool.run");
    view.cancel = label("tool.cancel");
    ask_ = std::make_unique<AskWindow>(*canvas_, theme_, AskEvents{
        [this, action = info.id, id = required->id, params = std::move(params)](std::string value) {
            dispatcher_.post([this, action, id, params, value = std::move(value)]() mutable {
                params[id] = std::move(value);
                ask_.reset();
                queue(action, params);
            });
        },
        [this] { quit(); }});
    ask_->open(std::move(view), required->secret, menu_ && shown_ ? menu_->anchor() : cursor());
}

void App::queue(const std::string& action, const Json& params) {
    auto files = contextFiles();
    if (!files) return;
    Json job = Json::Object{{"action", action}, {"files", std::move(*files)}, {"params", params}};
    work([this, job = std::move(job)]() -> std::function<void()> {
        std::string error;
        PipeReply reply{false, {}, std::string(missingPipe)};
        if (dumpJson(job).size() < pipeLimit) reply = pipeRequest("run_action", job);
        if (!reply.ok) error = reply.error == missingPipe ? startWorker(job) : "palette.error.launch";
        return [this, error] {
            if (error.empty()) quit();
            else fail(error);
        };
    });
}

void App::command(const std::string& action, const Json& params) {
    AllowSetForegroundWindow(ASFW_ANY);
    work([this, action, params]() -> std::function<void()> {
        const auto reply = pipeRequest("run_action", Json::Object{{"action", action}, {"params", params.isObject() ? params : Json(Json::Object{})}});
        bool ok = reply.ok;
        if (!ok && reply.error == missingPipe && action == "app.settings") {
            ok = static_cast<bool>(launchProcess(executableDir() / L"mt-studio.exe", {}));
        }
        return [this, ok] {
            if (ok) quit();
            else fail("palette.error.core");
        };
    });
}

void App::input(Invocation call) {
    if (model_->contextPending) {
        waiting_ = [this, call = std::move(call)] { input(call); };
        startSign();
        return;
    }
    if (model_->context.kind != ContextKind::None || !session_->hasTarget()) {
        manual(model_->lastTextAction(), model_->context.text);
        return;
    }
    work([this] {
        const auto selected = std::make_shared<std::string>();
        session_->replace([selected](std::string text) -> std::optional<std::string> {
            *selected = std::move(text);
            return std::nullopt;
        }, ReplaceMode::Selection);
        return [this, selected] {
            manual(model_->lastTextAction(), *selected);
        };
    });
}

void App::manual(std::string action, std::string input) {
    ResultRequest request;
    request.action = std::move(action);
    request.input = std::move(input);
    request.manual = true;
    result(std::move(request));
}

void App::result(ResultRequest request) {
    if (menu_) menu_->hide();
    result_ = std::make_unique<ResultWindow>(*canvas_, *model_, theme_, ResultEvents{
        [this](std::string text) {
            dispatcher_.post([this, text = std::move(text)] { copy(text); });
        },
        [this] { quit(); }});
    result_->open(std::move(request), menu_ && shown_ ? menu_->anchor() : cursor());
}

void App::copy(std::string text) {
    if (!copyText(dispatcher_.handle(), text)) {
        fail("palette.error.clipboard");
        return;
    }
    result_.reset();
    toast(label("palette.toast.copied"), previewText(text), ToastKind::Success);
}

void App::toast(std::wstring title, std::wstring preview, ToastKind kind) {
    if (result_) return;
    notified_ = kind != ToastKind::Progress;
    toast_ = std::make_unique<ToastWindow>(*canvas_, theme_, [this] {
        notified_ = false;
        if (!replacing_) quit();
    });
    toast_->open({std::move(title), std::move(preview), kind}, cursor());
}

void App::fail(std::string_view key) {
    logEvent(key, 0);
    if (result_) {
        MessageBeep(MB_ICONERROR);
        return;
    }
    toast(label(key), {}, ToastKind::Error);
}

}
