#include "window.h"

#include "engines/engines.h"
#include "fetch.h"
#include "home.h"
#include "palette/window.h"
#include "programs.h"
#include "resource.h"
#include "shared/i18n.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='amd64' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace mt::setup {
namespace {

constexpr PointF windowSize{720, 548};
constexpr float edge = 28;
constexpr UINT finishedMessage = WM_APP + 1;
constexpr UINT_PTR progressTimer = 1;

enum Id {
    Next = IDOK, Cancel = IDCANCEL, Back = 10, Language, RemoveLink, OpenHome,
    ChoiceAll = 101, ChoiceLight, ChoiceCustom,
    Tree = 110, SelectAll, SelectNone,
    ProgramEdit = 120, HomeEdit, ProgramBrowse, HomeBrowse, Autostart, ShellMenu, Keep, Load, WithHome
};

enum class Page { Choice, Modules, Folders, Work, End, Remove };

std::wstring label(std::string_view key) { return utf8ToWide(tr(key)).value_or(L""); }

std::wstring filled(std::wstring text, std::initializer_list<std::wstring> values) {
    std::size_t from = 0;
    for (const auto& value : values) {
        const auto at = text.find(L"{}", from);
        if (at == text.npos) break;
        text.replace(at, 2, value);
        from = at + value.size();
    }
    return text;
}

std::wstring sizeText(std::uint64_t bytes) {
    const bool large = bytes >= 1 << 20;
    const auto value = std::max<std::uint64_t>(1, (bytes + (large ? 1ull << 19 : 512)) >> (large ? 20 : 10));
    return filled(label(large ? "setup.size.mb" : "setup.size.kb"), {std::to_wstring(value)});
}

std::string itemTitle(const std::string& id) {
    const auto own = "module." + id, name = tr(own);
    return name.empty() || name == own ? tr("action." + id) : name;
}

struct Node {
    int group = 0, item = -1;
    HTREEITEM handle = nullptr;
    std::wstring size;
};

class SetupWindow final : public palette::Window {
public:
    SetupWindow(Session session, Mode mode, std::filesystem::path target) : session_(std::move(session)),
        theme_(systemContrast(Settings::load().theme())), field_(theme_.field), surface_(theme_.surface) {
        const auto root = Settings::load().root;
        fresh_ = !session_.present;
        const Json& options = root;
        autostart_ = fresh_ || options["autostart"].asBool();
        shellMenu_ = fresh_ || options["shellMenu"].asBool();
        keep_ = !session_.installed || session_.installed->keepFiles;
        folderText_ = session_.folder.native();
        homeText_ = session_.home.native();
        files_ = session_.files();
        choice_ = fresh_ ? ChoiceAll : ChoiceCustom;
        page_ = mode == Mode::Remove ? Page::Remove : session_.inside ? Page::Modules : Page::Choice;
        first_ = page_;
        removing_ = mode == Mode::Remove;
        moving_ = mode == Mode::Move;
        if (moving_) homeText_ = target.native();
        create(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, L"MultiTool.Setup");
        const auto icon = [](int metric) {
            return reinterpret_cast<LPARAM>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_MULTITOOL), IMAGE_ICON, GetSystemMetrics(metric), GetSystemMetrics(metric), LR_SHARED));
        };
        SendMessageW(handle(), WM_SETICON, ICON_BIG, icon(SM_CXICON));
        SendMessageW(handle(), WM_SETICON, ICON_SMALL, icon(SM_CXSMICON));
        const BOOL dark = ((theme_.surface >> 8) & 255) < 128;
        const COLORREF caption = palette::gdiColor(theme_.surface), text = palette::gdiColor(theme_.text);
        DwmSetWindowAttribute(handle(), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(handle(), DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(handle(), DWMWA_TEXT_COLOR, &text, sizeof(text));
        dark_ = dark;
        POINT cursor{};
        GetCursorPos(&cursor);
        const auto screen = palette::screenAt(cursor);
        scale_ = screen.scale;
        resize((screen.work.left + screen.work.right) / 2, (screen.work.top + screen.work.bottom) / 2);
        if (moving_) start();
        else open(page_);
        ShowWindow(handle(), SW_SHOW);
    }

    ~SetupWindow() override {
        worker_ = {};
        clear();
        if (font_) DeleteObject(font_);
        if (images_) ImageList_Destroy(images_);
        destroy();
    }

    int run() {
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (message.message == WM_KEYDOWN && (message.wParam == VK_TAB || message.wParam == VK_UP || message.wParam == VK_DOWN || message.wParam == VK_SPACE) && !keyboard_) {
                keyboard_ = true;
                render();
            }
            if (message.message == WM_LBUTTONDOWN && keyboard_) {
                keyboard_ = false;
                render();
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN) {
                const auto id = GetDlgCtrlID(GetFocus());
                press(id == Back || id == Language || id == RemoveLink || id == OpenHome || id == SelectAll || id == SelectNone || id == ProgramBrowse || id == HomeBrowse || id == Cancel ? id : Next);
                continue;
            }
            if (IsDialogMessageW(handle(), &message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return report_.ok ? 0 : 1;
    }

private:
    struct Control {
        int id;
        HWND window;
        RectF box;
        std::wstring text, note;
        enum Kind { Plain, Primary, Link, Radio, Check, Native } kind;
        bool hovered = false;
    };

    struct Label {
        std::wstring text;
        RectF box;
        TextStyle style;
        uint32_t color;
    };

    RECT pixels(RectF rect) const {
        const auto value = [&](float dips) { return static_cast<LONG>(std::lround(dips * scale_)); };
        return {value(rect.left), value(rect.top), value(rect.right), value(rect.bottom)};
    }

    void resize(int centerX, int centerY) {
        auto area = pixels({0, 0, windowSize.x, windowSize.y});
        AdjustWindowRectExForDpi(&area, static_cast<DWORD>(GetWindowLongPtrW(handle(), GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongPtrW(handle(), GWL_EXSTYLE)), static_cast<UINT>(std::lround(scale_ * 96)));
        const int width = area.right - area.left, height = area.bottom - area.top;
        SetWindowPos(handle(), nullptr, centerX - width / 2, centerY - height / 2, width, height, SWP_NOZORDER);
        canvas_.begin({1, 1}, scale_, 14);
        canvas_.finish();
        if (font_) DeleteObject(font_);
        font_ = palette::createFont(canvas_.font(), 14, scale_);
        makeImages();
    }

    void makeImages() {
        if (images_) ImageList_Destroy(images_);
        const int side = static_cast<int>(std::lround(20 * scale_));
        images_ = ImageList_Create(side, side, ILC_COLOR32, 4, 0);
        for (int state = 0; state < 4; ++state) {
            canvas_.paint({20, 20}, scale_, 14, [&] { if (state) box({2, 2, 18, 18}, state == 2, state == 3); });
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            void* data = nullptr;
            const HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
            const HDC dc = CreateCompatibleDC(nullptr);
            const auto old = SelectObject(dc, bitmap);
            BitBlt(dc, 0, 0, side, side, canvas_.dc(), 0, 0, SRCCOPY);
            GdiFlush();
            for (int i = 0; i < side * side; ++i) {
                auto* pixel = static_cast<std::uint8_t*>(data) + i * 4;
                if (pixel[3]) for (int part = 0; part < 3; ++part) pixel[part] = static_cast<std::uint8_t>(std::min(255, pixel[part] * 255 / pixel[3]));
            }
            SelectObject(dc, old);
            DeleteDC(dc);
            ImageList_Add(images_, bitmap, nullptr);
            DeleteObject(bitmap);
        }
    }

    void box(RectF rect, bool checked, bool partial = false) {
        canvas_.fill(rect, checked || partial ? theme_.accentFill : theme_.field, 4);
        if (!checked && !partial) canvas_.border(rect, theme_.borderControl, 4);
        if (checked) canvas_.icon("ui.check", {rect.left + 2, rect.top + 2}, rect.right - rect.left - 4, theme_.onAccent);
        if (partial) canvas_.fill({rect.left + 4, rect.top + 7, rect.right - 4, rect.bottom - 7}, theme_.onAccent, 1);
    }

    void clear() {
        tree_ = programEdit_ = homeEdit_ = nullptr;
        for (const auto& control : controls_) DestroyWindow(control.window);
        controls_.clear();
        labels_.clear();
        nodes_.clear();
    }

    HWND add(int id, Control::Kind kind, std::wstring text, RectF area, std::wstring note = {}, const wchar_t* type = L"BUTTON", DWORD style = 0) {
        DWORD look = WS_CHILD | WS_VISIBLE | WS_TABSTOP | style;
        if (kind == Control::Radio) look |= BS_AUTORADIOBUTTON;
        else if (kind == Control::Check) look |= BS_AUTOCHECKBOX;
        const auto rect = pixels(area);
        const HWND window = CreateWindowExW(0, type, text.c_str(), look, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
            handle(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!window) throw std::runtime_error("CreateWindowEx");
        SendMessageW(window, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
        controls_.push_back({id, window, area, std::move(text), std::move(note), kind});
        return window;
    }

    void say(std::wstring text, RectF area, float size = 14, uint32_t color = 0, bool strong = false, int lines = 1) {
        labels_.push_back({std::move(text), area, {size, std::round(size * 1.45f), strong, false, DWRITE_TEXT_ALIGNMENT_LEADING, lines}, color ? color : theme_.text});
    }

    float width(const std::wstring& text) {
        return std::max(96.0f, std::ceil(canvas_.measure(text, {14, 20}).x) + 36);
    }

    void footer(const std::wstring& next, const std::wstring& cancel, bool back, bool primary = true) {
        float right = windowSize.x - edge;
        const float top = windowSize.y - 56;
        const auto place = [&](int id, Control::Kind kind, const std::wstring& text) {
            const float wide = width(text);
            add(id, kind, text, {right - wide, top, right, top + 34});
            right -= wide + 10;
        };
        if (!next.empty()) place(Next, primary ? Control::Primary : Control::Plain, next);
        if (back) place(Back, Control::Plain, label("setup.back"));
        if (!cancel.empty()) place(Cancel, Control::Plain, cancel);
    }

    std::wstring title() const {
        return label(moving_ ? "setup.title.move" : removing_ ? "setup.title.remove" : fresh_ ? "setup.title.install" : session_.samePackage() || !session_.main ? "setup.title.change" : "setup.title.update");
    }

    std::wstring actionName() const { return label(fresh_ ? "setup.install" : session_.samePackage() ? "setup.apply" : "setup.update"); }

    bool portable() const { return session_.installed && session_.installed->portable; }

    ModuleSelection picked() const {
        return choice_ == ChoiceAll ? allModules(session_.catalog) : choice_ == ChoiceLight ? lightModules(session_.catalog) : session_.selected;
    }

    std::uint64_t diskSize(const ModuleSelection& selected) const {
        auto total = selectionSize(session_.catalog, selected, files_);
        if (keep_) total += cacheSize();
        return total;
    }

    std::uint64_t loadSize(const ModuleSelection& selected, std::wstring* names = nullptr) const {
        std::uint64_t bytes = 0;
        for (const auto& id : absentEngines(session_.catalog, selected, session_.packages(), session_.folder)) {
            const auto size = engineDownloadSize(id, false);
            if (!size) continue;
            bytes += size;
            if (names) *names += (names->empty() ? L"" : L", ") + utf8ToWide(findEngineInfo(id)->name).value_or(L"");
        }
        return bytes;
    }

    std::wstring sizeLine(const ModuleSelection& selected) const {
        const auto load = loadSize(selected);
        return load ? filled(label("setup.size.load"), {sizeText(diskSize(selected)), sizeText(load)}) : sizeText(diskSize(selected));
    }

    std::uint64_t cacheSize() const {
        std::uint64_t total = 0;
        for (const auto& [name, file] : files_) if (!name.starts_with("engines/")) total += file.size;
        return total * 45 / 100;
    }

    void open(Page page) {
        clear();
        page_ = page;
        hint_.clear();
        SetWindowTextW(handle(), title().c_str());
        const auto head = [&](const std::wstring& text, const std::wstring& lead) {
            say(text, {edge, 20, windowSize.x - 140, 54}, 22, 0, true);
            say(lead, {edge, 56, windowSize.x - edge, 78}, 14, theme_.textMuted);
        };
        if (page != Page::Work && page != Page::End) add(Language, Control::Link, label("setup.language"), {windowSize.x - edge - 76, 24, windowSize.x - edge, 50});
        switch (page) {
        case Page::Choice: {
            head(title(), label("setup.lead.choice"));
            float top = 100;
            for (const auto& [id, name] : {std::pair{ChoiceAll, "setup.choice.all"}, std::pair{ChoiceLight, "setup.choice.light"}, std::pair{ChoiceCustom, "setup.choice.custom"}}) {
                const HWND radio = add(id, Control::Radio, label(name), {edge, top, windowSize.x - edge, top + 88}, label(std::string(name) + ".about"), L"BUTTON", id == ChoiceAll ? WS_GROUP : 0);
                if (choice_ == id) SendMessageW(radio, BM_SETCHECK, BST_CHECKED, 0);
                top += 100;
            }
            if (session_.installed) add(RemoveLink, Control::Link, label("setup.remove.link"), {edge, windowSize.y - 56, edge + 180, windowSize.y - 22}, {}, L"BUTTON", WS_GROUP);
            footer(label("setup.next"), label("setup.cancel"), false);
            SetFocus(find(choice_)->window);
            break;
        }
        case Page::Modules:
            head(label("setup.title.modules"), label("setup.lead.modules"));
            buildTree();
            add(SelectAll, Control::Plain, label("setup.modules.all"), {windowSize.x - edge - 264, 436, windowSize.x - edge - 136, 466});
            add(SelectNone, Control::Plain, label("setup.modules.none"), {windowSize.x - edge - 126, 436, windowSize.x - edge, 466});
            if (session_.inside) add(RemoveLink, Control::Link, label("setup.remove.link"), {edge, windowSize.y - 56, edge + 180, windowSize.y - 22});
            footer(session_.inside ? actionName() : label("setup.next"), label("setup.cancel"), first_ != page);
            SetFocus(tree_);
            break;
        case Page::Folders: buildFolders(head); break;
        case Page::Work:
            say(label(moving_ ? "setup.title.move" : removing_ ? "setup.title.removing" : "setup.title.work"), {edge, 20, windowSize.x - edge, 54}, 22, 0, true);
            footer({}, removing_ ? std::wstring() : label("setup.cancel"), false);
            break;
        case Page::End: buildEnd(head); break;
        case Page::Remove: {
            head(title(), label("setup.lead.remove"));
            say(session_.folder.native(), {edge, 100, windowSize.x - edge, 122});
            const HWND check = portable() ? nullptr : add(WithHome, Control::Check, label("setup.option.home"), {edge, 150, windowSize.x - edge, 200},
                filled(label("setup.option.home.about"), {session_.home.native()}));
            if (check && withHome_) SendMessageW(check, BM_SETCHECK, BST_CHECKED, 0);
            footer(label("setup.remove"), label("setup.cancel"), first_ != page);
            SetFocus(find(Cancel)->window);
            break;
        }
        }
        render();
    }

    template<class Head>
    void buildFolders(const Head& head) {
        head(label("setup.title.folders"), label("setup.lead.folders"));
        const auto selected = picked();
        const auto field = [&](int edit, int browse, const char* name, const std::wstring& value, float top) {
            say(label(name), {edge, top, windowSize.x - edge, top + 22});
            const float end = windowSize.x - edge - 116;
            const HWND window = add(edit, Control::Native, {}, {edge + 10, top + 33, end - 10, top + 53}, {}, L"EDIT", ES_AUTOHSCROLL);
            SetWindowTextW(window, value.c_str());
            add(browse, Control::Plain, label("setup.folder.browse"), {end + 10, top + 26, windowSize.x - edge, top + 60});
            return window;
        };
        programEdit_ = field(ProgramEdit, ProgramBrowse, "setup.folder.program", folderText_, 92);
        homeEdit_ = field(HomeEdit, HomeBrowse, "setup.folder.home", homeText_, 164);
        if (session_.present) {
            SendMessageW(programEdit_, EM_SETREADONLY, TRUE, 0);
            EnableWindow(find(ProgramBrowse)->window, FALSE);
        }
        float top = 244;
        const auto check = [&](int id, const std::wstring& text, bool value) {
            const HWND window = add(id, Control::Check, text, {edge, top, windowSize.x - edge, top + 28});
            if (value) SendMessageW(window, BM_SETCHECK, BST_CHECKED, 0);
            top += 34;
        };
        check(Autostart, label("setup.option.autostart"), autostart_);
        check(ShellMenu, label("setup.option.menu"), shellMenu_);
        check(Keep, filled(label("setup.option.keep"), {sizeText(cacheSize())}), keep_);
        std::wstring names;
        const auto bytes = loadSize(selected, &names);
        canLoad_ = bytes > 0;
        if (canLoad_) check(Load, filled(label("setup.option.download"), {sizeText(bytes), names}), load_);
        say(filled(label("setup.modules.total"), {sizeLine(selected)}), {edge, top + 10, windowSize.x - edge, top + 32}, 14, theme_.textMuted);
        hintTop_ = top + 36;
        footer(actionName(), label("setup.cancel"), true);
        SetFocus(find(Next)->window);
    }

    template<class Head>
    void buildEnd(const Head& head) {
        const bool ok = report_.ok;
        head(label(ok ? (removing_ ? "setup.title.removed" : "setup.title.done") : report_.cancelled ? "setup.title.cancelled" : "setup.title.failed"), {});
        float top = 72;
        const auto line = [&](const std::wstring& text, uint32_t color = 0) {
            const TextStyle style{14, 20, false, false, DWRITE_TEXT_ALIGNMENT_LEADING, 6};
            const float tall = canvas_.measure(text, style, windowSize.x - 2 * edge).y;
            say(text, {edge, top, windowSize.x - edge, top + tall + 2}, 14, color, false, 6);
            top += tall + 14;
        };
        if (ok && removing_) line(label(withHome_ ? "setup.done.remove.home" : "setup.done.remove"));
        else if (ok) {
            line(label(moving_ ? "setup.done.move" : "setup.done.install"));
            if (!portable()) line(filled(label("setup.done.home"), {homeText_}), theme_.textMuted);
            if (!report_.missingEngines.empty()) {
                std::wstring names;
                for (const auto& id : report_.missingEngines) {
                    const auto* info = findEngineInfo(id);
                    names += (names.empty() ? L"" : L", ") + utf8ToWide(info ? info->name : id).value_or(L"");
                }
                line(filled(label("setup.done.missing"), {names}), theme_.warning);
            }
        } else if (report_.cancelled) {
            line(label("setup.cancelled.text"));
        } else {
            line(utf8ToWide(tr(report_.errorKey)).value_or(L""));
            if (!report_.errorDetail.empty()) line(utf8ToWide(report_.errorDetail).value_or(L""), theme_.textMuted);
        }
        if (ok) {
            if (!removing_ && !portable()) add(OpenHome, Control::Link, label("setup.open_home"), {edge, windowSize.y - 56, edge + 240, windowSize.y - 22});
            footer(label("setup.finish"), {}, false);
        } else {
            footer(label("setup.retry"), label("setup.close"), false);
        }
        SetFocus(find(Next)->window);
    }

    void buildTree() {
        tree_ = add(Tree, Control::Native, {}, {edge + 1, 93, windowSize.x - edge - 1, 423}, {}, WC_TREEVIEWW,
            TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_CHECKBOXES);
        SetWindowSubclass(tree_, treeProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
        SetWindowTheme(tree_, dark_ ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        TreeView_SetExtendedStyle(tree_, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
        TreeView_SetBkColor(tree_, palette::gdiColor(theme_.field));
        TreeView_SetTextColor(tree_, palette::gdiColor(theme_.text));
        TreeView_SetItemHeight(tree_, static_cast<int>(std::lround(28 * scale_)));
        const auto standard = TreeView_SetImageList(tree_, images_, TVSIL_STATE);
        if (standard && standard != images_) ImageList_Destroy(standard);
        const auto insert = [&](HTREEITEM parent, std::string_view text, Node node, std::uint64_t bytes) {
            node.size = bytes >= 100 << 10 ? sizeText(bytes) : L"";
            nodes_.push_back(node);
            auto name = utf8ToWide(text).value_or(L"");
            TVINSERTSTRUCTW entry{};
            entry.hParent = parent;
            entry.hInsertAfter = TVI_LAST;
            entry.itemex.mask = TVIF_TEXT | TVIF_PARAM;
            entry.itemex.pszText = name.data();
            entry.itemex.lParam = static_cast<LPARAM>(nodes_.size() - 1);
            return nodes_.back().handle = TreeView_InsertItem(tree_, &entry);
        };
        for (std::size_t i = 0; i < session_.catalog.groups.size(); ++i) {
            const auto& group = session_.catalog.groups[i];
            ModuleSelection whole;
            for (const auto& item : group.items) whole.insert(item.id);
            const auto parent = insert(TVI_ROOT, tr("module.group." + group.id), {static_cast<int>(i)}, selectionSize(session_.catalog, whole, files_) - selectionSize(session_.catalog, {}, files_));
            for (std::size_t j = 0; j < group.items.size(); ++j)
                insert(parent, itemTitle(group.items[j].id), {static_cast<int>(i), static_cast<int>(j)}, moduleSize(session_.catalog, group.items[j], files_));
        }
        showChecks();
        TreeView_SelectItem(tree_, TreeView_GetRoot(tree_));
    }

    void showChecks() {
        totals_ = sizeLine(session_.selected);
        for (const auto& node : nodes_) {
            const auto& group = session_.catalog.groups[static_cast<std::size_t>(node.group)];
            int state = 1;
            if (node.item >= 0) state = session_.selected.contains(group.items[static_cast<std::size_t>(node.item)].id) ? 2 : 1;
            else {
                const auto count = std::ranges::count_if(group.items, [&](const auto& item) { return session_.selected.contains(item.id); });
                state = count == 0 ? 1 : static_cast<std::size_t>(count) == group.items.size() ? 2 : 3;
            }
            TreeView_SetItemState(tree_, node.handle, INDEXTOSTATEIMAGEMASK(state), TVIS_STATEIMAGEMASK);
        }
    }

    void toggle(HTREEITEM handle) {
        const auto found = std::ranges::find(nodes_, handle, &Node::handle);
        if (found == nodes_.end()) return;
        const auto& items = session_.catalog.groups[static_cast<std::size_t>(found->group)].items;
        const auto flip = [&](const auto& list) {
            const bool all = std::ranges::all_of(list, [&](const auto& item) { return session_.selected.contains(item.id); });
            for (const auto& item : list) {
                if (all) session_.selected.erase(item.id);
                else session_.selected.insert(item.id);
            }
        };
        if (found->item < 0) flip(items);
        else flip(std::span(&items[static_cast<std::size_t>(found->item)], 1));
        hint_.clear();
        showChecks();
        render();
    }

    static LRESULT CALLBACK treeProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
        auto& self = *reinterpret_cast<SetupWindow*>(data);
        if (message == WM_KEYDOWN && wParam == VK_SPACE) {
            self.toggle(TreeView_GetSelection(window));
            return 0;
        }
        if (message == WM_CHAR && wParam == L' ') return 0;
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
            TVHITTESTINFO hit{};
            hit.pt = {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            TreeView_HitTest(window, &hit);
            const bool leaf = hit.hItem && TreeView_GetParent(window, hit.hItem);
            if (hit.hItem && (hit.flags & TVHT_ONITEMSTATEICON || (leaf && hit.flags & (TVHT_ONITEMLABEL | TVHT_ONITEMRIGHT)))) {
                SetFocus(window);
                TreeView_SelectItem(window, hit.hItem);
                self.toggle(hit.hItem);
                return 0;
            }
        }
        if (message == WM_NCDESTROY) RemoveWindowSubclass(window, treeProcedure, 1);
        return DefSubclassProc(window, message, wParam, lParam);
    }

    Control* find(int id) {
        const auto found = std::ranges::find(controls_, id, &Control::id);
        return found == controls_.end() ? nullptr : &*found;
    }

    void draw(const Control& control) {
        const auto& area = control.box;
        const bool on = SendMessageW(control.window, BM_GETCHECK, 0, 0) == BST_CHECKED, enabled = IsWindowEnabled(control.window);
        TextStyle style{14, 20, false, false, DWRITE_TEXT_ALIGNMENT_CENTER};
        switch (control.kind) {
        case Control::Native: return;
        case Control::Primary:
            canvas_.fill(area, control.hovered ? theme_.accentFillHover : theme_.accentFill, 7);
            canvas_.text(control.text, area, style, theme_.onAccent);
            break;
        case Control::Plain:
            canvas_.fill(area, control.hovered && enabled ? theme_.surfaceHover : theme_.surface, 7);
            canvas_.border(area, enabled ? theme_.borderControl : theme_.border, 7);
            canvas_.text(control.text, area, style, enabled ? theme_.text : theme_.textDisabled);
            break;
        case Control::Link:
            style.align = control.id == Language ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING;
            canvas_.text(control.text, area, style, control.hovered ? theme_.text : theme_.accentFg);
            break;
        case Control::Radio: {
            style.align = DWRITE_TEXT_ALIGNMENT_LEADING;
            canvas_.fill(area, on ? theme_.surfaceSelected : control.hovered ? theme_.surfaceHover : theme_.surface, 9);
            canvas_.border(area, on ? theme_.accentFg : theme_.border, 9);
            const PointF center{area.left + 28, area.top + 28};
            canvas_.disc(center, 9, theme_.field, on ? theme_.accentFg : theme_.borderControl);
            if (on) canvas_.disc(center, 5, theme_.accentFg, theme_.accentFg);
            style.strong = true;
            style.size = 15;
            canvas_.text(control.text, {area.left + 52, area.top + 16, area.right - 300, area.top + 38}, style, theme_.text);
            style.strong = false;
            style.size = 14;
            style.lines = 2;
            canvas_.text(control.note, {area.left + 52, area.top + 42, area.right - 20, area.top + 64}, style, theme_.textMuted);
            style.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
            style.lines = 1;
            const auto selected = control.id == ChoiceAll ? allModules(session_.catalog) : control.id == ChoiceLight ? lightModules(session_.catalog) : session_.selected;
            if (control.id != ChoiceCustom || !fresh_) canvas_.text(sizeLine(selected), {area.right - 300, area.top + 16, area.right - 20, area.top + 38}, style, theme_.textMuted);
            break;
        }
        case Control::Check:
            style.align = DWRITE_TEXT_ALIGNMENT_LEADING;
            box({area.left + 2, area.top + 5, area.left + 20, area.top + 23}, on);
            canvas_.text(control.text, {area.left + 32, area.top + 4, area.right, area.top + 24}, style, theme_.text);
            if (!control.note.empty()) canvas_.text(control.note, {area.left + 32, area.top + 26, area.right, area.top + 46}, style, theme_.textMuted);
            break;
        }
        if (keyboard_ && GetFocus() == control.window) {
            const float grow = control.kind == Control::Link || control.kind == Control::Check ? 0.0f : 2.0f;
            canvas_.border({area.left - grow, area.top - grow, area.right + grow, area.bottom + grow}, theme_.accentFg, 8);
        }
    }

    void render() {
        canvas_.nativeFrame = true;
        canvas_.paint(windowSize, scale_, 14, [&] {
            canvas_.fill({0, 0, windowSize.x, windowSize.y}, theme_.surface);
            canvas_.fill({0, windowSize.y - 72, windowSize.x, windowSize.y - 71}, theme_.border);
            for (const auto& text : labels_) canvas_.text(text.text, text.box, text.style, text.color);
            if (page_ == Page::Modules) {
                canvas_.fill({edge, 92, windowSize.x - edge, 424}, theme_.field);
                canvas_.border({edge, 92, windowSize.x - edge, 424}, theme_.border);
                std::size_t all = 0;
                for (const auto& group : session_.catalog.groups) all += group.items.size();
                const auto total = filled(label("setup.modules.total"), {totals_}) + L"  ·  " +
                    filled(label("setup.modules.count"), {std::to_wstring(session_.selected.size()), std::to_wstring(all)});
                canvas_.text(hint_.empty() ? total : hint_, {edge, 441, windowSize.x - edge - 280, 461}, {14, 20}, hint_.empty() ? theme_.textMuted : theme_.danger);
            }
            if (page_ == Page::Folders) {
                for (const HWND edit : {programEdit_, homeEdit_}) {
                    const auto& area = std::ranges::find(controls_, edit, &Control::window)->box;
                    const RectF frame{area.left - 10, area.top - 7, area.right + 10, area.bottom + 7};
                    canvas_.fill(frame, theme_.field, 7);
                    canvas_.border(frame, GetFocus() == edit ? theme_.accentFg : theme_.borderControl, 7);
                }
                if (!hint_.empty()) canvas_.text(hint_, {edge, hintTop_, windowSize.x - edge, hintTop_ + 40}, {14, 20, false, false, DWRITE_TEXT_ALIGNMENT_LEADING, 2}, theme_.danger);
            }
            if (page_ == Page::Work) {
                const auto step = current();
                static constexpr const char* names[]{"check", "unpack", "download", "stop", "replace", "move", "finish"};
                const float part = step.total ? std::min(1.0f, static_cast<float>(step.done) / static_cast<float>(step.total)) : 0.0f;
                canvas_.text(label(std::string("setup.stage.") + names[static_cast<int>(step.stage)]), {edge, 210, windowSize.x - edge - 80, 232}, {14, 20}, theme_.text);
                const RectF bar{edge, 244, windowSize.x - edge, 252};
                canvas_.fill(bar, theme_.field, 4);
                canvas_.border(bar, theme_.border, 4);
                if (step.total) {
                    canvas_.text(std::to_wstring(static_cast<int>(part * 100)) + L"%", {windowSize.x - edge - 80, 210, windowSize.x - edge, 232},
                        {14, 20, false, false, DWRITE_TEXT_ALIGNMENT_TRAILING}, theme_.textMuted);
                    canvas_.fill({bar.left, bar.top, bar.left + std::max(8.0f, (bar.right - bar.left) * part), bar.bottom}, theme_.accentFill, 4);
                }
            }
            for (const auto& control : controls_) draw(control);
        });
        canvas_.nativeFrame = false;
        InvalidateRect(handle(), nullptr, FALSE);
        for (const auto& control : controls_) if (control.kind != Control::Native) InvalidateRect(control.window, nullptr, FALSE);
    }

    Step current() {
        const std::scoped_lock lock(mutex_);
        return step_;
    }

    void keepFields() {
        if (programEdit_) folderText_ = palette::windowText(programEdit_);
        if (homeEdit_) homeText_ = palette::windowText(homeEdit_);
    }

    void browse(bool home) {
        keepFields();
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
        dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        Microsoft::WRL::ComPtr<IShellItem> chosen;
        PWSTR name = nullptr;
        if (FAILED(dialog->Show(handle())) || FAILED(dialog->GetResult(&chosen)) || FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &name))) return;
        std::filesystem::path path = name;
        CoTaskMemFree(name);
        std::error_code error;
        if (home) {
            const bool ours = std::filesystem::is_empty(path, error) || ownHome(path);
            homeText_ = (ours ? path : path / L"MultiTool").native();
            SetWindowTextW(homeEdit_, homeText_.c_str());
        } else {
            folderText_ = programFolder(path).native();
            SetWindowTextW(programEdit_, folderText_.c_str());
        }
        hint_.clear();
        render();
    }

    void begin() {
        keepFields();
        while (!folderText_.empty() && folderText_.back() == L'\\' && folderText_.size() > 3) folderText_.pop_back();
        if (!removing_) {
            auto problem = folderProblem(folderText_);
            if (problem.empty() && !portable()) problem = homeProblem(homeText_, folderText_);
            if (problem.empty() && picked().empty()) problem = "setup.error.empty";
            if (!problem.empty()) {
                hint_ = label(problem);
                render();
                return;
            }
        }
        Plan plan;
        plan.folder = folderText_;
        plan.home = homeText_;
        plan.selected = picked();
        plan.autostart = autostart_;
        plan.shellMenu = shellMenu_;
        plan.language = tr("setup.language") == "English" ? "ru" : "en";
        if (plan.language == systemLanguage()) plan.language = "system";
        plan.keepFiles = keep_;
        plan.portable = portable();
        plan.download = canLoad_ && load_;
        if (session_.inside) {
            plan.autostart.reset();
            plan.shellMenu.reset();
            plan.language.clear();
            plan.download = load_;
        }
        start(plan);
    }

    void start(const Plan& plan = {}) {
        report_ = {};
        step_ = {};
        open(Page::Work);
        SetTimer(handle(), progressTimer, 60, nullptr);
        worker_ = std::jthread([this, plan](std::stop_token stop) {
            const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
            const Watch watch = [this](const Step& step) {
                const std::scoped_lock lock(mutex_);
                step_ = step;
            };
            auto report = moving_ ? moveHome(session_.folder, homeText_, stop, watch) : removing_ ? uninstall(session_.folder, withHome_, watch) : install(session_.packages(), plan, stop, watch);
            if (com) CoUninitialize();
            {
                const std::scoped_lock lock(mutex_);
                report_ = std::move(report);
            }
            PostMessageW(handle(), finishedMessage, 0, 0);
        });
    }

    void press(int id) {
        switch (id) {
        case ChoiceAll: case ChoiceLight: case ChoiceCustom:
            choice_ = id;
            break;
        case Next:
            if (!find(Next)) return;
            if (page_ == Page::Choice) return open(choice_ == ChoiceCustom ? Page::Modules : Page::Folders);
            if (page_ == Page::Modules) {
                if (session_.selected.empty()) {
                    hint_ = label("setup.error.empty");
                    break;
                }
                choice_ = ChoiceCustom;
                if (session_.inside && !session_.main) return failed({"setup.error.no_package", {}});
                return session_.inside ? begin() : open(Page::Folders);
            }
            if (page_ == Page::Folders || page_ == Page::Remove) return begin();
            if (page_ == Page::End) {
                if (report_.ok) DestroyWindow(handle());
                else if (moving_) start();
                else open(removing_ ? Page::Remove : session_.inside ? Page::Modules : Page::Folders);
                return;
            }
            return;
        case Back:
            keepFields();
            if (removing_ && first_ != Page::Remove) removing_ = false;
            return open(page_ == Page::Folders && choice_ == ChoiceCustom ? Page::Modules : first_);
        case Cancel:
            if (page_ == Page::Work) {
                if (find(Cancel)) worker_.request_stop();
                return;
            }
            DestroyWindow(handle());
            return;
        case Language:
            keepFields();
            setLanguage(tr("setup.language") == "English" ? "en" : "ru");
            return open(page_);
        case RemoveLink:
            removing_ = true;
            return open(Page::Remove);
        case OpenHome:
            ShellExecuteW(handle(), L"open", homeText_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        case SelectAll: case SelectNone:
            session_.selected = id == SelectAll ? allModules(session_.catalog) : ModuleSelection{};
            hint_.clear();
            showChecks();
            break;
        case ProgramBrowse: return browse(false);
        case HomeBrowse: return browse(true);
        case Autostart: case ShellMenu: case Keep: case Load: case WithHome: {
            const bool on = SendMessageW(find(id)->window, BM_GETCHECK, 0, 0) == BST_CHECKED;
            (id == Autostart ? autostart_ : id == ShellMenu ? shellMenu_ : id == Keep ? keep_ : id == Load ? load_ : withHome_) = on;
            if (id == Keep) {
                keepFields();
                open(page_);
                SetFocus(find(Keep)->window);
            }
            break;
        }
        default: return;
        }
        render();
    }

    void failed(const Failure& failure) {
        report_ = {};
        report_.errorKey = failure.key;
        report_.errorDetail = failure.detail;
        open(Page::End);
    }

    LRESULT drawTree(NMTVCUSTOMDRAW& draw) {
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
            const bool chosen = draw.nmcd.uItemState & CDIS_SELECTED;
            draw.nmcd.uItemState &= ~static_cast<UINT>(CDIS_SELECTED | CDIS_HOT | CDIS_FOCUS);
            draw.clrText = palette::gdiColor(theme_.text);
            draw.clrTextBk = palette::gdiColor(chosen ? theme_.surfaceSelected : theme_.field);
            return CDRF_NOTIFYPOSTPAINT;
        }
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPOSTPAINT) {
            const auto index = static_cast<std::size_t>(draw.nmcd.lItemlParam);
            if (index < nodes_.size() && !nodes_[index].size.empty()) {
                RECT area = draw.nmcd.rc;
                area.right -= static_cast<LONG>(14 * scale_);
                SetBkMode(draw.nmcd.hdc, TRANSPARENT);
                SetTextColor(draw.nmcd.hdc, palette::gdiColor(theme_.textMuted));
                DrawTextW(draw.nmcd.hdc, nodes_[index].size.c_str(), -1, &area, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            }
        }
        return CDRF_DODEFAULT;
    }

    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override {
        switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(handle(), &paint);
            BitBlt(dc, 0, 0, canvas_.size().cx, canvas_.size().cy, canvas_.dc(), 0, 0, SRCCOPY);
            EndPaint(handle(), &paint);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
            SetTextColor(reinterpret_cast<HDC>(wParam), palette::gdiColor(theme_.text));
            SetBkColor(reinterpret_cast<HDC>(wParam), palette::gdiColor(theme_.field));
            return reinterpret_cast<LRESULT>(field_.get());
        case WM_NOTIFY: {
            const auto& header = *reinterpret_cast<const NMHDR*>(lParam);
            if (header.code != NM_CUSTOMDRAW) break;
            if (header.idFrom == Tree) return drawTree(*reinterpret_cast<NMTVCUSTOMDRAW*>(lParam));
            auto& draw = *reinterpret_cast<NMCUSTOMDRAW*>(lParam);
            auto* control = find(static_cast<int>(header.idFrom));
            if (!control || draw.dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
            const auto area = pixels(control->box);
            BitBlt(draw.hdc, 0, 0, area.right - area.left, area.bottom - area.top, canvas_.dc(), area.left, area.top, SRCCOPY);
            return CDRF_SKIPDEFAULT;
        }
        case WM_COMMAND:
            if (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS) {
                if (page_ == Page::Folders && programEdit_ && homeEdit_) render();
                return 0;
            }
            if (HIWORD(wParam) == BN_CLICKED) press(LOWORD(wParam));
            return 0;
        case WM_SETCURSOR: {
            const auto over = reinterpret_cast<HWND>(wParam);
            bool changed = false;
            for (auto& control : controls_) {
                const bool hovered = control.window == over;
                changed |= hovered != control.hovered && control.kind != Control::Native;
                control.hovered = hovered;
            }
            if (changed) render();
            break;
        }
        case WM_TIMER:
            if (page_ == Page::Work) {
                const auto step = current();
                if (step.stage >= Stage::Stop && !moving_) for (std::size_t i = controls_.size(); i--;) if (controls_[i].id == Cancel) {
                    DestroyWindow(controls_[i].window);
                    controls_.erase(controls_.begin() + static_cast<std::ptrdiff_t>(i));
                }
                render();
            }
            return 0;
        case finishedMessage:
            KillTimer(handle(), progressTimer);
            worker_ = {};
            open(Page::End);
            return 0;
        case WM_DPICHANGED: {
            const auto& area = *reinterpret_cast<const RECT*>(lParam);
            scale_ = static_cast<float>(LOWORD(wParam)) / 96;
            keepFields();
            resize((area.left + area.right) / 2, (area.top + area.bottom) / 2);
            open(page_);
            return 0;
        }
        case WM_CLOSE:
            if (page_ == Page::Work) {
                if (find(Cancel)) worker_.request_stop();
                return 0;
            }
            DestroyWindow(handle());
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
        }
        return Window::message(message, wParam, lParam);
    }

    Session session_;
    Canvas canvas_;
    Theme theme_;
    palette::Brush field_, surface_;
    FileList files_;
    std::vector<Control> controls_;
    std::vector<Label> labels_;
    std::vector<Node> nodes_;
    HWND tree_ = nullptr, programEdit_ = nullptr, homeEdit_ = nullptr;
    HFONT font_ = nullptr;
    HIMAGELIST images_ = nullptr;
    std::wstring folderText_, homeText_, hint_, totals_;
    float scale_ = 1, hintTop_ = 0;
    int choice_ = ChoiceAll;
    Page page_ = Page::Choice, first_ = Page::Choice;
    bool fresh_ = true, dark_ = true, autostart_ = true, shellMenu_ = true, keep_ = true, load_ = true, withHome_ = false, removing_ = false, moving_ = false,
        canLoad_ = false, keyboard_ = false;
    std::mutex mutex_;
    Step step_;
    Report report_;
    std::jthread worker_;
};

}

int showWindow(Session session, Mode mode, const std::filesystem::path& target) {
    SetupWindow window(std::move(session), mode, target);
    return window.run();
}

}
