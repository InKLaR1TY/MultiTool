#include "progress.h"
#include "shared/i18n.h"
#include "shared/log.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

namespace mt::worker {
namespace {

constexpr float width = 380.0F;
constexpr float header = 36.0F;
constexpr float padding = 14.0F;
constexpr unsigned closeId = 100;
constexpr unsigned firstRowId = 110;
constexpr ULONGLONG fadeTime = 120;
constexpr uint32_t warningLight = 0x8a5800;
constexpr uint32_t warningDark = 0xf0b64e;

uint32_t color(const Json& field, uint32_t fallback) {
    const auto& value = field.asString();
    if (value.size() != 7 || value.front() != '#') return fallback;
    uint32_t rgbValue = 0;
    const auto parsed = std::from_chars(value.data() + 1, value.data() + value.size(), rgbValue, 16);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() ? rgbValue : fallback;
}

uint32_t mix(uint32_t first, uint32_t second, double ratio) {
    uint32_t result = 0;
    for (unsigned shift : {0U, 8U, 16U}) {
        const auto one = static_cast<double>((first >> shift) & 255);
        const auto two = static_cast<double>((second >> shift) & 255);
        result |= static_cast<uint32_t>(std::lround(std::lerp(one, two, ratio))) << shift;
    }
    return result;
}

double luminance(uint32_t value) {
    const auto linear = [&](unsigned shift) {
        const double channel = static_cast<double>((value >> shift) & 255) / 255.0;
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(16) + 0.7152 * linear(8) + 0.0722 * linear(0);
}

double contrast(uint32_t one, uint32_t two) {
    const auto a = luminance(one);
    const auto b = luminance(two);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

std::wstring label(std::string_view key) {
    return utf8ToWide(tr(key)).value_or(L"");
}

std::wstring formatLabel(std::string_view key, std::wstring_view one, std::wstring_view two = {}) {
    auto output = label(key);
    if (const auto at = output.find(L"%2"); at != std::wstring::npos) output.replace(at, 2, two);
    if (const auto at = output.find(L"%1"); at != std::wstring::npos) output.replace(at, 2, one);
    return output;
}

std::wstring upper(std::string_view value) {
    auto result = utf8ToWide(value).value_or(L"");
    for (auto& ch : result) if (ch >= L'a' && ch <= L'z') ch = static_cast<wchar_t>(ch - L'a' + L'A');
    return result;
}

std::wstring outputSize(std::uintmax_t bytes) {
    for (const auto& [unit, key] : {std::pair{1048576U, "worker.mb"}, {1024U, "worker.kb"}}) {
        if (bytes < unit) continue;
        const auto tenths = static_cast<std::uintmax_t>(std::round(static_cast<double>(bytes) / unit * 10.0));
        const auto fraction = tenths % 10;
        auto value = std::to_wstring(tenths / 10);
        if (fraction) value += label("worker.decimal") + std::to_wstring(fraction);
        return formatLabel(key, value);
    }
    return formatLabel("worker.bytes", std::to_wstring(bytes));
}

bool warned(const Row& row) {
    return row.phase == Phase::Done && !row.result.warningKey.empty();
}

std::wstring details(const Row& row, std::wstring_view target, bool animations) {
    if (row.phase == Phase::Failed) {
        return formatLabel("worker.failed", utf8ToWide(fullMessage(row.result)).value_or(L""));
    }
    if (warned(row)) return formatLabel("worker.warning", utf8ToWide(fullMessage(row.result)).value_or(L""));
    if (row.phase == Phase::Done) {
        return row.outputBytes ? formatLabel("worker.done_size", outputSize(*row.outputBytes)) : label("worker.done");
    }
    if (row.phase == Phase::Cancelled) return label("worker.cancelled");
    auto route = row.phase == Phase::Queued ? label("worker.queued")
        : row.from.empty() ? std::wstring(target) : upper(row.from) + L" → " + std::wstring(target);
    if (row.progress.secondsRemaining && *row.progress.secondsRemaining > 0)
        route += formatLabel("worker.remaining", timeLeft(*row.progress.secondsRemaining));
    else if (row.phase == Phase::Running && !row.progress.fraction && !animations)
        route += label("worker.working");
    return route;
}

enum class Command { None, Log, Retry, Reveal, Cancel };

Command buttonCommand(const Row& row, unsigned button) {
    if (row.phase == Phase::Failed) return button ? Command::Retry : Command::Log;
    if (warned(row)) return button ? Command::Reveal : Command::Log;
    if (button) return Command::None;
    if (row.phase == Phase::Done) return Command::Reveal;
    if (row.phase == Phase::Cancelled) return Command::Retry;
    return Command::Cancel;
}

std::string_view buttonKey(Command command) {
    switch (command) {
    case Command::Log: return "worker.log";
    case Command::Retry: return "worker.retry";
    case Command::Reveal: return "worker.reveal";
    case Command::Cancel: return "worker.cancel";
    default: return {};
    }
}

float buttonWidth(Command command) {
    if (command == Command::None) return 0.0F;
    return command == Command::Reveal ? 130.0F : command == Command::Log ? 62.0F : 78.0F;
}

constexpr float buttonGap = 3.0F;

float buttonsWidth(const Row& row) {
    const auto second = buttonWidth(buttonCommand(row, 1));
    return buttonWidth(buttonCommand(row, 0)) + (second > 0 ? second + buttonGap : 0.0F);
}

COLORREF rgb(uint32_t color) {
    return RGB((color >> 16) & 255, (color >> 8) & 255, color & 255);
}

bool reveal(const std::filesystem::path& path) {
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) return false;
    const HRESULT status = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    CoTaskMemFree(item);
    return SUCCEEDED(status);
}

}

std::wstring timeLeft(double seconds) {
    const auto total = static_cast<unsigned>(std::clamp(std::ceil(seconds), 0.0, 359999.0));
    const auto two = [](unsigned value) { return (value < 10 ? L"0" : L"") + std::to_wstring(value); };
    const auto minutes = total / 60 % 60;
    return (total >= 3600 ? std::to_wstring(total / 3600) + L":" + two(minutes) : std::to_wstring(minutes)) +
        L":" + two(total % 60);
}

ProgressStyle progressStyle(const Settings& settings) {
    auto theme = settings.theme();
    const auto& config = settings.root["theme"];
    const auto& mode = config["mode"].asString();
    Settings systemTheme;
    systemTheme.root = Json::Object{{"theme", Json::Object{{"mode", mode}}}};
    const bool light = mode == "purple-light" || (mode == "system" && systemTheme.theme().surface == 0xffffff);
    const uint32_t background = light ? 0xf5f3f9 : 0x15121c;
    const uint32_t surface = light ? 0xffffff : 0x1f1a2b;
    const uint32_t text = light ? 0x1c1724 : 0xece8f5;
    const auto& entry = config[light ? "light" : "dark"];
    theme.background = color(entry["background"], light ? background : color(config["background"], background));
    theme.surface = color(entry["surface"], light ? surface : color(config["surface"], surface));
    theme.text = color(entry["text"], light ? text : color(config["text"], text));
    const auto baseAccent = color(config["accent"], 0x7c4dff);
    theme.accent = baseAccent;
    for (int step = 1; contrast(theme.accent, 0xffffff) < 4.5 && contrast(theme.accent, 0x15121c) < 4.5; ++step)
        theme.accent = mix(baseAccent, 0, 0.02 * step);
    theme.danger = light ? 0xb42030 : 0xff7a85;
    if (theme.background == background && theme.surface == surface && theme.text == text && baseAccent == 0x7c4dff) {
        theme.surfaceHover = light ? 0xf2edff : 0x2e224d;
        theme.border = light ? 0xe4e0ea : 0x383343;
        theme.textMuted = light ? 0x615a6e : 0xa4a0ae;
    } else {
        theme.surfaceHover = mix(theme.surface, baseAccent, light ? 0.10 : 0.16);
        theme.border = mix(theme.surface, theme.text, 0.14);
        const auto selected = mix(theme.surface, baseAccent, light ? 0.18 : 0.28);
        theme.textMuted = theme.text;
        for (int step = 50; step > 0; --step) {
            const auto muted = mix(theme.text, theme.surface, step / 100.0);
            const uint32_t backgrounds[]{theme.background, theme.surface, theme.surfaceHover, selected};
            if (std::ranges::all_of(backgrounds, [&](uint32_t against) { return contrast(muted, against) >= 4.5; })) {
                theme.textMuted = muted;
                break;
            }
        }
    }
    return {theme, light};
}

ProgressWindow::ProgressWindow(Batch& batch, Theme theme, bool light, std::string target)
    : batch_(batch), theme_(theme), light_(light), target_(upper(target)) {}

ProgressWindow::~ProgressWindow() {
    if (window_) DestroyWindow(window_);
}

int ProgressWindow::px(float dip) const {
    return static_cast<int>(std::lround(dip * static_cast<float>(dpi_) / 96.0F));
}

float ProgressWindow::rowHeight() const {
    return 56.0F + 2.0F * std::round(10.0F * theme_.density);
}

float ProgressWindow::rowTop(std::size_t row) const {
    return header + static_cast<float>(row) * rowHeight();
}

float ProgressWindow::rightEdge() const {
    return width - padding - (snapshot_.rows.size() > rowLimit ? 8.0F : 0.0F);
}

bool ProgressWindow::create(HINSTANCE instance, Snapshot snapshot) {
    snapshot_ = std::move(snapshot);
    control_ = RegisterWindowMessageW(controlMessage.data());
    if (!control_ || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write_.GetAddressOf())))) return false;
    WNDCLASSW klass{};
    klass.lpfnWndProc = procedure;
    klass.hInstance = instance;
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    klass.lpszClassName = windowClass.data();
    if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_CONTROLPARENT,
        windowClass.data(), label("worker.title").c_str(), WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 1, 1, nullptr, nullptr, instance, this);
    if (!window_) return false;

    const auto makeButton = [&](unsigned id) {
        return CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
    };
    close_ = makeButton(closeId);
    if (!close_) return false;
    SetWindowTextW(close_, label("worker.hide").c_str());
    for (std::size_t row = 0; row < rowLimit; ++row) {
        for (unsigned button = 0; button < 2; ++button) {
            buttons_[row][button] = makeButton(firstRowId + static_cast<unsigned>(row) * 2 + button);
            if (!buttons_[row][button]) return false;
        }
    }
    dpi_ = GetDpiForWindow(window_);
    const auto corners = theme_.radius > 0 ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    createTooltip(instance);
    followRunning();
    place();
    show();
    return true;
}

void ProgressWindow::createTooltip(HINSTANCE instance) {
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
        0, 0, 0, 0, window_, nullptr, instance, nullptr);
    if (!tooltip_) {
        logEvent("error.worker.window", GetLastError());
        return;
    }
    SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, px(width));
    SendMessageW(tooltip_, TTM_SETDELAYTIME, TTDT_AUTOPOP, 30000);
}

void ProgressWindow::layoutTooltip() {
    if (!tooltip_) return;
    for (std::size_t slot = 0; slot < rowLimit; ++slot) {
        TTTOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.uFlags = TTF_SUBCLASS;
        tool.hwnd = window_;
        tool.uId = slot + 1;
        SendMessageW(tooltip_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
        const auto index = offset_ + slot;
        if (index >= snapshot_.rows.size()) continue;
        const auto& row = snapshot_.rows[index];
        if (row.phase != Phase::Failed && !warned(row)) continue;
        tooltips_[slot] = details(row, target_, theme_.animations);
        const float line = rowTop(slot) + std::round(10.0F * theme_.density) + 20.0F;
        tool.rect = {px(padding), px(line), px(rightEdge() - buttonsWidth(row)), px(line + 20.0F)};
        tool.lpszText = tooltips_[slot].data();
        SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
}

LONG ProgressWindow::freeBottom(const RECT& base) const {
    std::vector<RECT> others;
    for (HWND other = nullptr; (other = FindWindowExW(nullptr, other, windowClass.data(), nullptr)) != nullptr;) {
        RECT bounds{};
        if (other != window_ && IsWindowVisible(other) && GetWindowRect(other, &bounds)) others.push_back(bounds);
    }
    std::ranges::sort(others, std::ranges::greater{}, &RECT::bottom);
    RECT place = base;
    for (const auto& bounds : others) {
        RECT overlap{};
        if (IntersectRect(&overlap, &place, &bounds)) OffsetRect(&place, 0, bounds.top - px(8) - place.bottom);
    }
    return place.bottom;
}

void ProgressWindow::place() {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor)) return;
    const auto height = rowTop(std::min(rowLimit, snapshot_.rows.size()));
    RECT area{monitor.rcWork.right - px(width + 12), monitor.rcWork.bottom - px(height + 12), 0, 0};
    area.right = area.left + px(width);
    area.bottom = area.top + px(height);
    const LONG stacked = freeBottom(area) - px(height);
    SetWindowPos(window_, HWND_TOPMOST, area.left, stacked >= monitor.rcWork.top ? stacked : area.top,
        px(width), px(height), SWP_NOACTIVATE);
    layoutButtons();
}

void ProgressWindow::show() {
    if (visible()) return;
    shown_ = GetTickCount64();
    if (theme_.animations) {
        SetWindowLongPtrW(window_, GWL_EXSTYLE, GetWindowLongPtrW(window_, GWL_EXSTYLE) | WS_EX_LAYERED);
        SetLayeredWindowAttributes(window_, 0, 0, LWA_ALPHA);
        if (theme_.radius > 0) {
            RECT client{};
            GetClientRect(window_, &client);
            const int diameter = px(2.0F * std::max(1.0F, theme_.radius - 2.0F));
            if (const HRGN region = CreateRoundRectRgn(0, 0, client.right + 1, client.bottom + 1, diameter, diameter);
                region && !SetWindowRgn(window_, region, FALSE)) DeleteObject(region);
        }
    }
    ShowWindow(window_, SW_SHOWNOACTIVATE);
}

void ProgressWindow::hide() {
    ShowWindow(window_, SW_HIDE);
}

bool ProgressWindow::visible() const {
    return window_ && IsWindowVisible(window_);
}

bool ProgressWindow::hovered() const {
    RECT bounds{};
    POINT cursor{};
    return visible() && GetWindowRect(window_, &bounds) && GetCursorPos(&cursor) && PtInRect(&bounds, cursor);
}

bool ProgressWindow::animating() const {
    return visible() && theme_.animations &&
        ((GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_LAYERED) ||
         std::ranges::any_of(snapshot_.rows, [](const Row& row) {
            return row.phase == Phase::Running && !row.progress.fraction;
        }));
}

void ProgressWindow::update(Snapshot snapshot) {
    bool layoutChanged = snapshot.finished != snapshot_.finished || snapshot.revision != snapshot_.revision;
    bool contentChanged = layoutChanged;
    for (std::size_t i = offset_; i < offset_ + rowLimit && i < snapshot.rows.size(); ++i) {
        const auto& previous = snapshot_.rows[i];
        const auto& fresh = snapshot.rows[i];
        layoutChanged = layoutChanged || previous.phase != fresh.phase;
        contentChanged = contentChanged || previous.from != fresh.from || previous.progress != fresh.progress;
    }
    snapshot_ = std::move(snapshot);
    if (layoutChanged || follow_) {
        const auto previous = offset_;
        followRunning();
        if (layoutChanged || offset_ != previous) {
            layoutButtons();
            contentChanged = true;
        }
    }
    if (!visible()) return;
    seen_ = seen_ || snapshot_.complete();
    if (theme_.animations && (GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_LAYERED)) {
        const auto elapsed = GetTickCount64() - shown_;
        if (elapsed < fadeTime) SetLayeredWindowAttributes(window_, 0, static_cast<BYTE>(elapsed * 255 / fadeTime), LWA_ALPHA);
        else {
            SetLayeredWindowAttributes(window_, 0, 255, LWA_ALPHA);
            SetWindowLongPtrW(window_, GWL_EXSTYLE, GetWindowLongPtrW(window_, GWL_EXSTYLE) & ~WS_EX_LAYERED);
            SetWindowRgn(window_, nullptr, TRUE);
            RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
    }
    if (contentChanged || animating()) InvalidateRect(window_, nullptr, FALSE);
}

void ProgressWindow::followRunning() {
    if (!follow_ || snapshot_.rows.size() <= rowLimit) return;
    auto it = std::ranges::find(snapshot_.rows, Phase::Running, &Row::phase);
    if (it == snapshot_.rows.end()) it = std::ranges::find(snapshot_.rows, Phase::Failed, &Row::phase);
    if (it == snapshot_.rows.end()) return;
    const auto index = static_cast<std::size_t>(it - snapshot_.rows.begin());
    if (index < offset_) offset_ = index;
    if (index >= offset_ + rowLimit) offset_ = index + 1 - rowLimit;
}

void ProgressWindow::scroll(int rows) {
    if (snapshot_.rows.size() <= rowLimit) return;
    follow_ = false;
    const auto maximum = static_cast<long long>(snapshot_.rows.size() - rowLimit);
    offset_ = static_cast<std::size_t>(std::clamp(static_cast<long long>(offset_) + rows, 0LL, maximum));
    layoutButtons();
    InvalidateRect(window_, nullptr, FALSE);
}

void ProgressWindow::layoutButtons() {
    if (!close_) return;
    MoveWindow(close_, px(width - 32), px(4), px(28), px(28), TRUE);
    ShowWindow(close_, SW_SHOWNOACTIVATE);
    for (std::size_t i = 0; i < rowLimit; ++i) {
        const auto index = offset_ + i;
        auto right = rightEdge();
        for (unsigned j = 2; j-- > 0;) {
            const auto hwnd = buttons_[i][j];
            if (!hwnd) continue;
            const auto action = index < snapshot_.rows.size() ? buttonCommand(snapshot_.rows[index], j) : Command::None;
            if (action == Command::None) {
                ShowWindow(hwnd, SW_HIDE);
                continue;
            }
            const auto size = buttonWidth(action);
            SetWindowTextW(hwnd, label(buttonKey(action)).c_str());
            MoveWindow(hwnd, px(right - size), px(rowTop(i) + std::round(10.0F * theme_.density) + 18), px(size), px(24), TRUE);
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            right -= size + buttonGap;
        }
    }
    layoutTooltip();
}

void ProgressWindow::openLog(const Row& row) {
    const auto path = localDataDir() / L"logs" / L"conversion.txt";
    auto contents = wideToUtf8(row.source.native()).value_or("") + "\r\n" + fullMessage(row.result) + "\r\n";
    if (row.result.log) contents += "\r\n" + *row.result.log;
    const bool saved = writeFileAtomic(path, contents);
    if (!saved || reinterpret_cast<INT_PTR>(ShellExecuteW(window_, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        MessageBoxW(window_, label("error.worker.log").c_str(), label("worker.title").c_str(), MB_OK | MB_ICONERROR);
}

void ProgressWindow::command(unsigned id) {
    if (id == closeId) {
        hide();
        return;
    }
    if (id < firstRowId || id >= firstRowId + rowLimit * 2) return;
    const auto index = offset_ + (id - firstRowId) / 2;
    if (index >= snapshot_.rows.size()) return;
    const auto button = (id - firstRowId) % 2;
    const auto& row = snapshot_.rows[index];
    const auto action = buttonCommand(row, button);
    if (action == Command::Reveal) {
        if (!reveal(row.result.output)) MessageBoxW(window_, label("error.worker.reveal").c_str(),
            label("worker.title").c_str(), MB_OK | MB_ICONERROR);
    } else if (action == Command::Log) {
        openLog(row);
    } else if (action == Command::Retry) {
        batch_.retry(index);
    } else if (action == Command::Cancel) {
        batch_.cancel(index);
    }
}

void ProgressWindow::drawButton(const DRAWITEMSTRUCT& item) const {
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    RECT bounds = item.rcItem;
    SetDCBrushColor(item.hDC, rgb(theme_.surface));
    FillRect(item.hDC, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    if (pressed || (item.itemState & (ODS_HOTLIGHT | ODS_FOCUS))) {
        auto pen = SelectObject(item.hDC, GetStockObject(NULL_PEN));
        auto brush = SelectObject(item.hDC, GetStockObject(DC_BRUSH));
        SetDCBrushColor(item.hDC, rgb(theme_.surfaceHover));
        const int diameter = px(std::round(theme_.radius / 2.0F) * 2.0F);
        RoundRect(item.hDC, bounds.left, bounds.top, bounds.right, bounds.bottom, diameter, diameter);
        SelectObject(item.hDC, brush);
        SelectObject(item.hDC, pen);
    }
    if (item.CtlID == closeId) {
        auto pen = SelectObject(item.hDC, GetStockObject(DC_PEN));
        SetDCPenColor(item.hDC, rgb(theme_.text));
        const int x = (bounds.left + bounds.right) / 2, y = (bounds.top + bounds.bottom) / 2;
        const int radius = px(6);
        MoveToEx(item.hDC, x - radius, y - radius, nullptr);
        LineTo(item.hDC, x + radius, y + radius);
        MoveToEx(item.hDC, x + radius, y - radius, nullptr);
        LineTo(item.hDC, x - radius, y + radius);
        SelectObject(item.hDC, pen);
    } else {
        wchar_t value[128]{};
        GetWindowTextW(item.hwndItem, value, static_cast<int>(std::size(value)));
        const auto font = CreateFontW(-px(std::round(12.0F * theme_.fontSize / 7.0F) / 2.0F), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe UI");
        const auto previous = SelectObject(item.hDC, font);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, rgb(theme_.text));
        DrawTextW(item.hDC, value, -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(item.hDC, previous);
        DeleteObject(font);
    }
    if (item.itemState & ODS_FOCUS) {
        InflateRect(&bounds, -1, -1);
        DrawFocusRect(item.hDC, &bounds);
    }
}

void ProgressWindow::text(std::wstring_view value, D2D1_RECT_F box, float size, uint32_t color,
    bool strong, bool mono, bool right, bool middle) {
    if (value.empty() || box.right <= box.left) return;
    using Microsoft::WRL::ComPtr;
    ComPtr<IDWriteTextFormat> formatObject;
    const auto weight = strong ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    const auto fontSize = std::round(size * theme_.fontSize / 7.0F) / 2.0F;
    const wchar_t* font = mono ? L"Cascadia Mono" : L"Segoe UI Variable Text";
    if (FAILED(write_->CreateTextFormat(font, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"", &formatObject))) return;
    formatObject->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    formatObject->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (right) formatObject->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);

    const auto available = box.right - box.left;
    const auto height = box.bottom - box.top;
    const auto layoutFor = [&](std::wstring_view content, ComPtr<IDWriteTextLayout>& layout) {
        return write_->CreateTextLayout(content.data(), static_cast<UINT32>(content.size()), formatObject.Get(),
            available, height, layout.ReleaseAndGetAddressOf());
    };
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(layoutFor(value, layout))) return;
    DWRITE_TEXT_METRICS metrics{};
    if (middle && SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.width > available) {
        for (auto keep = value.size() - 1; keep > 0; --keep) {
            auto head = (keep + 1) / 2;
            auto tail = value.size() - keep / 2;
            if (head > 0 && value[head - 1] >= 0xd800 && value[head - 1] <= 0xdbff) --head;
            if (tail < value.size() && value[tail] >= 0xdc00 && value[tail] <= 0xdfff) ++tail;
            const auto shortened = std::wstring(value.substr(0, head)) + L"…" + std::wstring(value.substr(tail));
            if (FAILED(layoutFor(shortened, layout))) return;
            if (SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.width <= available) break;
        }
    }
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    ComPtr<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(write_->CreateEllipsisTrimmingSign(formatObject.Get(), &ellipsis))) layout->SetTrimming(&trimming, ellipsis.Get());
    ComPtr<IDWriteTypography> typography;
    if (SUCCEEDED(write_->CreateTypography(&typography))) {
        typography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
        layout->SetTypography(typography.Get(), {0, static_cast<UINT32>(value.size())});
    }
    brush_->SetColor(D2D1::ColorF(color));
    surface_->DrawTextLayout(D2D1::Point2F(box.left, box.top), layout.Get(), brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void ProgressWindow::paint() {
    const auto height = rowTop(std::min(rowLimit, snapshot_.rows.size()));
    if (!surface_) {
        if (FAILED(d2d_->CreateHwndRenderTarget(D2D1::RenderTargetProperties(),
            D2D1::HwndRenderTargetProperties(window_, D2D1::SizeU(static_cast<UINT>(px(width)),
                static_cast<UINT>(px(height))), D2D1_PRESENT_OPTIONS_NONE), &surface_))) return;
        if (FAILED(surface_->CreateSolidColorBrush(D2D1::ColorF(theme_.text), &brush_))) {
            surface_.Reset();
            return;
        }
        surface_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
    }
    const auto rectangle = [&](D2D1_RECT_F area, uint32_t color) {
        brush_->SetColor(D2D1::ColorF(color));
        surface_->FillRectangle(area, brush_.Get());
    };
    const auto bar = [&](float x, float y, float end, uint32_t color) {
        if (end <= x) return;
        brush_->SetColor(D2D1::ColorF(color));
        surface_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, end, y + 4), 2, 2), brush_.Get());
    };
    const auto edge = static_cast<float>(dpi_ >= 168 ? 2 : 1) * 96.0F / static_cast<float>(dpi_);
    surface_->BeginDraw();
    surface_->Clear(D2D1::ColorF(theme_.surface));
    brush_->SetColor(D2D1::ColorF(theme_.border));
    surface_->DrawRectangle(D2D1::RectF(edge / 2, edge / 2, width - edge / 2, height - edge / 2), brush_.Get(), edge);
    text(label("worker.title"), D2D1::RectF(padding, 0, 210, header), 14, theme_.text, true);
    const auto count = formatLabel("worker.count", std::to_wstring(snapshot_.finished), std::to_wstring(snapshot_.rows.size()));
    text(count, D2D1::RectF(210, 0, width - 41, header), 12, theme_.textMuted, false, false, true);

    const uint32_t warning = light_ ? warningLight : warningDark;
    const float right = rightEdge();
    const float length = right - padding;
    for (std::size_t slot = 0; slot < rowLimit && offset_ + slot < snapshot_.rows.size(); ++slot) {
        const auto& row = snapshot_.rows[offset_ + slot];
        const float top = rowTop(slot);
        const float line = top + std::round(10.0F * theme_.density);
        rectangle(D2D1::RectF(edge, top, width - edge, top + edge), theme_.border);
        text(row.source.filename().native(), D2D1::RectF(padding, line, right - 49, line + 20), 14, theme_.text,
            false, false, false, true);
        if (row.progress.fraction) {
            const auto percent = formatLabel("worker.percent", std::to_wstring(std::lround(*row.progress.fraction * 100.0)));
            text(percent, D2D1::RectF(right - 48, line, right, line + 20), 12, theme_.textMuted, false, false, true);
        }
        const auto labelRight = right - buttonsWidth(row) - 5.0F;
        text(details(row, target_, theme_.animations), D2D1::RectF(padding, line + 20, labelRight, line + 40),
            12, row.phase == Phase::Failed ? theme_.danger : warned(row) ? warning : theme_.textMuted, false,
            row.phase == Phase::Running || row.phase == Phase::Queued);
        const float track = line + 46.0F;
        bar(padding, track, right, theme_.border);
        if (row.phase == Phase::Done) bar(padding, track, right, warned(row) ? warning : light_ ? 0x1d7a4c : 0x5cd49a);
        else if (row.progress.fraction) bar(padding, track, padding + length * static_cast<float>(*row.progress.fraction),
            row.phase == Phase::Failed ? theme_.danger : theme_.accent);
        else if (row.phase == Phase::Running) {
            const auto millis = static_cast<float>((GetTickCount64() - animated_) % 1200);
            const float start = padding + (theme_.animations ? length * 0.7F * millis / 1200.0F : 0.0F);
            bar(start, track, start + length * 0.3F, theme_.accent);
        }
    }
    if (snapshot_.rows.size() > rowLimit) {
        const auto travel = height - header - 8.0F;
        const auto countRows = static_cast<float>(snapshot_.rows.size());
        const auto thumb = std::max(12.0F, travel * static_cast<float>(rowLimit) / countRows);
        const auto top = header + 4.0F + (travel - thumb) * static_cast<float>(offset_) /
            (countRows - static_cast<float>(rowLimit));
        rectangle(D2D1::RectF(width - 9, top, width - 5, top + thumb), theme_.textMuted);
    }
    if (FAILED(surface_->EndDraw())) {
        brush_.Reset();
        surface_.Reset();
    }
}

LRESULT CALLBACK ProgressWindow::procedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<ProgressWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<ProgressWindow*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->dispatch(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT ProgressWindow::dispatch(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == control_ && wParam == 0) {
        show();
        return 0;
    }
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(window_, &ps);
        paint();
        EndPaint(window_, &ps);
        return 0;
    }
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        brush_.Reset();
        surface_.Reset();
        place();
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DISPLAYCHANGE:
        place();
        return 0;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) command(LOWORD(wParam));
        return 0;
    case WM_DRAWITEM:
        drawButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_MOUSEWHEEL:
        scroll(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -1 : 1);
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;
    case WM_LBUTTONDOWN:
        if (GET_X_LPARAM(lParam) > px(width - 13) && snapshot_.rows.size() > rowLimit) {
            const int travel = px(rowTop(rowLimit) - header);
            const double clicked = std::clamp(static_cast<double>(GET_Y_LPARAM(lParam) - px(header)) / travel, 0.0, 1.0);
            const auto destination = static_cast<int>(std::lround(clicked * static_cast<double>(snapshot_.rows.size() - rowLimit)));
            scroll(destination - static_cast<int>(offset_));
        } else {
            SetActiveWindow(window_);
            SetFocus(close_);
        }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) hide();
        else if (wParam == VK_PRIOR) scroll(-3);
        else if (wParam == VK_NEXT) scroll(3);
        else if (wParam == VK_UP) scroll(-1);
        else if (wParam == VK_DOWN) scroll(1);
        return 0;
    case WM_CLOSE:
        hide();
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

}

