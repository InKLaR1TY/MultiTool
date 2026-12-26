#include "app.h"

#include "shared/i18n.h"
#include "shared/paths.h"

#include <array>
#include <cstdio>

namespace mt::palette {
namespace {

Json asset(const wchar_t* name) {
    const auto source = readFile(assetsDir() / L"defaults" / name);
    return (source ? parseJson(*source) : std::nullopt).value_or(Json::Object{});
}

class Gallery {
public:
    Gallery(std::filesystem::path directory, std::string language, std::string mode, float scale)
        : directory_(std::move(directory)), language_(std::move(language)), mode_(std::move(mode)), scale_(scale) {}

    Model model(ContextKind kind) const {
        Settings settings;
        settings.root = asset(L"settings.json");
        settings.root["language"] = language_;
        settings.root["theme"]["mode"] = mode_ == "dark" ? "purple-dark" : "purple-light";
        Model result(std::move(settings), asset(L"menus.json"), {"text.upper", "text.lorem"});
        result.context.kind = kind;
        if (kind == ContextKind::Text) result.context.text = "ghbdtn, rfr ltkf? 'nj ntrcn gjlkby";
        if (kind == ContextKind::Files) {
            result.context.files = {L"C:\\Фото\\отпуск 1.png", L"C:\\Фото\\отпуск 2.png", L"C:\\Фото\\схема.jpg"};
            result.targets = {{"bmp", "tiff", "gif", "ico", "png"}, {"webp"}};
        }
        return result;
    }

    Theme theme() const {
        const auto base = model(ContextKind::None).settings.theme();
        return mode_ == "contrast" ? contrastTheme(base, {0x000000, 0xFFFFFF, 0x3FF23F, 0x1AEBFF, 0x000000}) : base;
    }

    void radial(const std::string& name, const Model& source, RadialState& state, bool above = false) {
        RadialView view;
        view.cancel = label("palette.cancel");
        view.back = label("palette.back");
        view.captionAbove = above;
        view.loading = source.loading() ? label("palette.loading.context") : source.contextProblem();
        view.paused = source.tray && source.status.paused;
        auto parent = state.keyboard ? state.focus : state.hover.path;
        if (!parent.empty()) parent.pop_back();
        if (state.hover.centre && !state.keyboard) parent = state.level;
        if (!parent.empty()) view.breadcrumb = source.location(state.tree, parent, true);
        const auto size = radialSize(state.metrics);
        begin(size);
        if (const auto dock = source.dock()) {
            view.dock = source.display(*dock);
            state.dock = radialDock(state.metrics);
        }
        drawRadial(canvas_, theme(), state, view, [&](const MenuNode& node) { return source.display(node); });
        save(name);
    }

    void panel(const std::string& name, MenuStyle style, const Model& source, const std::wstring& query,
        MenuPath level = {}, int selected = 0, int hovered = -1, bool hold = false) {
        PanelView view;
        auto root = source.menu(source.tray);
        view.placeholder = label("palette.search");
        view.footer = label("palette.footer");
        view.release = label("palette.footer.hold");
        view.empty = label(query.starts_with(L"=") ? "palette.empty.expression" : "palette.empty");
        view.query = query;
        view.hold = hold;
        view.state.selected = selected;
        view.state.hovered = hovered;
        view.breadcrumb = !level.empty();
        view.context = level.empty() ? source.contextLine() : source.location(root, level, false);
        if (query.empty()) {
            for (const auto& node : nodeAt(root, level)->children) view.rows.push_back(source.display(node));
        } else {
            view.answer = source.answer(query);
            for (auto& row : source.search(query, source.searchIndex(root))) {
                auto item = source.display(row.node);
                item.secondary = std::move(row.location);
                item.emphasis = std::move(row.emphasis);
                view.rows.push_back(std::move(item));
            }
        }
        view.showScroll = view.count() > 10;
        if (const auto dock = source.dock()) view.dock = source.display(*dock);
        if (style == MenuStyle::List) view.state.makeVisible(view.count());
        begin(panelSize(style, view, theme()));
        drawPanel(canvas_, theme(), style, view);
        save(name);
    }

    void result(const std::string& name, const Model& source, std::string_view action, std::string_view text,
        const std::function<void(ResultView&)>& adjust = {}) {
        ResultView view;
        MenuNode node;
        node.action = node.id = node.icon = action;
        node.titleKey = "action." + node.action;
        view.action = source.display(node);
        view.close = label("palette.result.close");
        view.copy = label("palette.result.copy");
        fillResult(source, action, text, view);
        if (adjust) adjust(view);
        begin({1, 1});
        canvas_.finish();
        const auto size = resultSize(canvas_, view);
        begin(size);
        drawResult(canvas_, theme(), view, size);
        save(name);
    }

    void ask(const std::string& name, const Model& source, const std::string& action, std::wstring files, std::wstring value) {
        AskView view;
        MenuNode node;
        node.action = node.id = node.icon = action;
        node.titleKey = "action." + action;
        view.action = source.display(node);
        view.files = std::move(files);
        view.label = label("tool.ask." + action);
        view.hint = label("tool.hint." + action);
        view.run = label("tool.run");
        view.cancel = label("tool.cancel");
        view.value = std::move(value);
        begin(askSize());
        drawAsk(canvas_, theme(), view);
        save(name);
    }

    void toast(const std::string& name, const ToastView& view) {
        begin({1, 1});
        canvas_.finish();
        const auto size = toastSize(canvas_, view);
        begin(size);
        drawToast(canvas_, theme(), size, view);
        save(name);
    }

    void draw() {
        drawRadials();
        drawPanels();
        drawResults();
    }

private:
    void begin(PointF size) {
        canvas_.begin(size, scale_, theme().fontSize);
        canvas_.fill({0, 0, size.x, size.y}, mode_ == "dark" ? 0x2B2A2E : 0xC9C7CE);
    }

    void save(const std::string& name) {
        canvas_.finish();
        canvas_.png(directory_ / (name + "-" + mode_ + "-" + std::to_string(std::lround(scale_ * 100)) + "-" + language_ + ".png"));
    }

    void drawRadials() {
        const RadialMetrics metrics;
        const auto at = [&](float radius, float angle) { return polar(radius, angle); };
        const auto text = model(ContextKind::Text);
        {
            RadialState state(text.menu(false), metrics, true);
            state.pointer(at(80, 0), 1);
            radial("radial-text-hold", text, state);
            state.pointer(at(0, 0), 2);
            radial("radial-text-centre", text, state);
            state.pointer(at(130, 60), 3);
            state.pointer(at(160, 35), 4);
            radial("radial-fan-case", text, state);
            state.pointer(at(80, 240), 5);
            state.pointer(at(130, 240), 6);
            state.pointer(at(160, 262), 7);
            radial("radial-fan-extract", text, state, true);
        }
        {
            RadialState state(text.menu(false), metrics, true);
            state.pointer(at(130, 180), 1);
            state.pointer(at(160, 200), 2);
            radial("radial-fan-lines", text, state);
            state.pointer(at(80, 300), 3);
            state.pointer(at(130, 300), 4);
            state.pointer(at(160, 300), 5);
            radial("radial-fan-misc", text, state);
        }
        {
            auto problem = model(ContextKind::None);
            problem.contextError = "error.platform.no_path";
            RadialState state(problem.menu(false), metrics, false);
            radial("radial-no-path", problem, state);
            panel("list-no-path", MenuStyle::List, problem, L"");
        }
        for (const bool explorer : {false, true}) {
            auto pending = model(ContextKind::None);
            pending.contextPending = true;
            pending.process = explorer ? L"explorer.exe" : L"notepad.exe";
            RadialState state(pending.menu(false), metrics, true);
            state.pointer({0, 0}, 1);
            radial(explorer ? "radial-loading-files" : "radial-loading", pending, state);
            if (!explorer) continue;
            state.pointer(at(80, 0), 2);
            radial("radial-loading-formats", pending, state);
        }
        {
            RadialState state(text.menu(false), metrics, false);
            state.pointer(at(80, 120), 1);
            state.pointer(at(80, 120), 300);
            state.enter();
            radial("radial-fan-clean-click", text, state);
        }
        const auto files = model(ContextKind::Files);
        {
            RadialState state(files.menu(false), metrics, false);
            state.pointer(at(80, 0), 1);
            radial("radial-files-click", files, state);
            state.pointer(at(80, 0), 300);
            state.pointer(at(160, 88), 301);
            radial("radial-files-disabled", files, state);
        }
        {
            auto tray = model(ContextKind::None);
            tray.tray = true;
            tray.status.paused = true;
            RadialState state(tray.menu(true), metrics, false);
            state.pointer(at(80, 288), 1);
            radial("radial-tray-paused", tray, state);
            state.pointer(at(80, 144), 2);
            radial("radial-tray-disabled", tray, state);
        }
        {
            auto book = model(ContextKind::Files);
            book.context.files = {L"C:\\Фото\\отчёт.pdf"};
            book.targets = {{"png", "jpg", "docx", "txt"}, {}};
            RadialState state(book.menu(false), metrics, false);
            state.pointer(at(80, 45), 1);
            state.pointer(at(80, 45), 300);
            radial("radial-files-pdf", book, state);
            panel("list-files-pdf", MenuStyle::List, book, L"");
        }
        const auto none = model(ContextKind::None);
        {
            RadialState state(none.menu(false), metrics, false);
            radial("radial-none-rest", none, state);
            state.pointer(at(80, 216), 1);
            radial("radial-none-hover", none, state);
        }
        {
            auto root = text.menu(false);
            MenuNode wideMenu = root;
            wideMenu.children.clear();
            for (const auto& group : root.children) for (const auto& child : group.children) wideMenu.children.push_back(child);
            RadialState state(wideMenu, metrics, false);
            state.pointer(at(80, 90), 1);
            radial("radial-eight-more", text, state);
            state.pointer(at(100, 315), 2);
            state.pointer(at(100, 315), 400);
            radial("radial-more-open", text, state);
            state.level = {7, 7};
            state.fan.clear();
            state.hover = {{}, true};
            state.keyboard = false;
            radial("radial-level-back", text, state);
        }
        for (const bool icons : {true, false}) {
            auto custom = metrics;
            custom.icons = icons;
            custom.labels = !icons;
            RadialState state(text.menu(false), custom, false);
            state.pointer(at(80, 60), 1);
            state.pointer(at(80, 60), 300);
            radial(icons ? "radial-icons-only" : "radial-labels-only", text, state);
        }
    }

    void drawPanels() {
        const auto text = model(ContextKind::Text);
        const auto files = model(ContextKind::Files);
        const auto none = model(ContextKind::None);
        panel("list-text", MenuStyle::List, text, L"", {}, 0, 2);
        panel("list-submenu", MenuStyle::List, text, L"", {1}, 3);
        panel("list-search", MenuStyle::List, text, L"стр", {}, 0, 3);
        panel("list-search-many", MenuStyle::List, text, L"с", {}, 11);
        panel("list-search-layout", MenuStyle::List, files, L"rjyd");
        panel("list-answer", MenuStyle::List, none, L"15% от 3400");
        panel("list-answer-units", MenuStyle::List, none, L"10 км в милях");
        panel("list-answer-error", MenuStyle::List, none, L"5/0");
        panel("list-empty", MenuStyle::List, none, L"щщщщ");
        panel("list-expression", MenuStyle::List, none, L"=");
        {
            auto pending = model(ContextKind::None);
            pending.contextPending = true;
            panel("list-loading", MenuStyle::List, pending, L"");
        }
        panel("grid-hold", MenuStyle::Grid, files, L"", {}, 0, 1, true);
        panel("list-web", MenuStyle::List, text, L"щщщщ");
        panel("list-hold", MenuStyle::List, files, L"", {}, 0, 1, true);
        panel("list-formats", MenuStyle::List, files, L"", {0}, 1);
        panel("grid-text", MenuStyle::Grid, text, L"", {}, 0, 2);
        panel("grid-submenu", MenuStyle::Grid, text, L"", {1}, 5);
        panel("grid-formats", MenuStyle::Grid, files, L"", {0}, 0, 5);
        panel("grid-none", MenuStyle::Grid, none, L"", {}, 1, 3);
    }

    void drawResults() {
        const auto text = model(ContextKind::Text);
        result("result-text", text, "text.extract_urls", "https://example.org/a\nhttps://example.org/very/long/address/that/does/not/fit/on/one/line?query=1");
        result("result-count", text, "text.count", R"({"characters":34,"nonSpace":29,"words":6,"lines":1,"paragraphs":1})");
        result("result-notice", text, "text.upper", "ПРИВЕТ, КАК ДЕЛА?", [](ResultView& view) {
            view.notice = label("error.platform.clipboard_changed");
            view.hovered = 3;
            view.focused = 2;
        });
        const auto manual = [&](ResultView& view) {
            view.manual = true;
            view.action.title = label("action.palette.input");
            view.action.icon = "palette.input";
            view.copy = label("palette.result.copy_result");
            view.input = label("palette.result.input");
        };
        result("result-input", text, "text.layout", "Привет, как дела?", [&](ResultView& view) {
            manual(view);
            view.picker = label("action.text.layout");
        });
        result("result-input-parameter", text, "text.regex_test", "12\n40", [&](ResultView& view) {
            manual(view);
            view.picker = label("action.text.regex_test");
            view.hasParameter = true;
            view.parameter = label("text.param.pattern");
        });
        for (const bool open : {false, true}) {
            result(open ? "result-error-details" : "result-error", text, "file.hash", {}, [&](ResultView& view) {
                view.error = true;
                view.action.title = label("palette.result.failed");
                view.body = label("error.convert.hash");
                view.details = L"file.open (5)";
                view.detailsLabel = label("palette.result.details");
                view.logLabel = label("palette.result.log");
                view.hasLog = true;
                view.detailOpen = open;
            });
        }
        ask("ask-pages", text, "pdf.extract", L"Отчёт за декабрь.pdf", {});
        ask("ask-password", text, "archive.lock", L"3 файла", L"●●●●●●●●");
        toast("toast-copied", {label("palette.toast.copied"), previewText("C:\\Фото\\отпуск 1.png\r\nC:\\Фото\\отпуск 2.png")});
        toast("toast-error", {label("palette.error.clipboard"), {}, ToastKind::Error});
        toast("toast-warning", {label("error.platform.clipboard_partial"), {}, ToastKind::Warning});
        toast("toast-progress", {label("palette.progress"), {}, ToastKind::Progress, 40});
    }

    std::filesystem::path directory_;
    std::string language_, mode_;
    float scale_;
    Canvas canvas_;
};

}

int renderTest(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return 1;
    for (const auto language : {"ru", "en"}) {
        for (const auto mode : {"dark", "light"}) {
            for (const float scale : {1.0f, 1.5f}) Gallery(directory, language, mode, scale).draw();
        }
        Gallery(directory, language, "contrast", 1).draw();
    }
    return 0;
}

}
