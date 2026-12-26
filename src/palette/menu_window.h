#pragma once

#include "accessibility.h"
#include "model.h"
#include "shared/win_handle.h"
#include "window.h"

namespace mt::palette {

struct MenuEvents {
    std::function<void(MenuNode)> run;
    std::function<void(wchar_t)> type;
    std::function<void(std::string)> copy;
    std::function<void(WPARAM, LPARAM)> control;
    std::function<void()> closed;
    std::function<void()> shown;
    std::function<HWND()> front = GetForegroundWindow;
};

UINT controlMessage();
ULONGLONG releaseTime(WPARAM message, ULONGLONG now);

class HoldGuard {
public:
    bool lost(bool ownerAlive, bool pressed, POINT pointer, ULONGLONG now);

private:
    bool pressed_ = false;
    std::optional<POINT> pointer_;
    ULONGLONG since_ = 0;
};

class MenuWindow : public Window {
public:
    MenuWindow(const MenuEvents& events, bool hold, DWORD style, bool visible);
    bool opened() const { return opened_; }
    bool waitsForContext() const { return waiting_; }
    void attach(Canvas& canvas, const Model& model, const Theme& theme);
    void hide();
    void retire();
    void guard(HANDLE owner, int button);
    virtual void update(MenuNode root) = 0;
    virtual void release(POINT point, ULONGLONG time) = 0;
    void cancel();
    virtual POINT anchor() const = 0;

protected:
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    virtual void tick() = 0;
    virtual void render() = 0;
    virtual AccessibleList accessible() const = 0;
    virtual void invoke(int index) = 0;
    virtual void collapse() {}
    void reveal();
    void activate();
    void awaitContext();
    void finish(const MenuNode& node);
    float opacity(ULONGLONG now) const;
    bool animating(ULONGLONG now) const;
    bool closed(ULONGLONG now);
    bool clickedOutside() const;

    static constexpr UINT_PTR frameTimer = 1;
    static constexpr ULONGLONG noticeTime = 150, contextWait = 400;
    const MenuEvents& events_;
    Canvas* canvas_ = nullptr;
    const Model* model_ = nullptr;
    Theme theme_{};
    Screen screen_{};
    bool hold_, opened_ = false, activated_ = false, waiting_ = false, animate_ = true, visible_;
    ULONGLONG openedAt_ = 0, closingAt_ = 0;
    std::optional<MenuNode> pending_, dock_;
    HWND beneath_ = nullptr;
    WinHandle owner_;
    int button_ = 0;
    HoldGuard guard_;
    std::unique_ptr<Accessibility> accessibility_;
};

class RadialWindow final : public MenuWindow {
public:
    RadialWindow(const MenuEvents& events, bool hold, bool visible);
    void open(MenuNode root, POINT wanted, bool keepLevel = false);
    void track(POINT cursor, ULONGLONG now);
    void update(MenuNode root) override;
    void release(POINT point, ULONGLONG time = GetTickCount64()) override;
    POINT anchor() const override { return center_; }

private:
    struct Shown {
        HitResult hover;
        MenuPath fan, level, focus;
        bool keyboard = false, loading = false;
        bool operator==(const Shown&) const = default;
    };

    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void tick() override;
    void render() override;
    AccessibleList accessible() const override;
    void invoke(int index) override;
    void collapse() override;
    void apply(const Selection& selection);
    void applyPending();
    void place(POINT wanted);
    void refresh();
    void key(WPARAM key);
    PointF relative(POINT point) const;
    Shown snapshot() const;

    std::unique_ptr<RadialState> state_;
    POINT center_{}, shift_{}, lastCursor_{};
    ULONGLONG shiftedAt_ = 0, shownAt_ = 0;
    bool captionAbove_ = false, pressed_ = false, carried_ = false;
    std::optional<Shown> shown_;
    RadialLayout lastLayout_, closingLayout_;
    ULONGLONG fanAt_ = 0, fadeAt_ = 0;
    bool fanClosing_ = false;
    std::vector<std::uint8_t> previous_;
};

class PanelWindow final : public MenuWindow {
public:
    enum class Placement { Cursor, Morph };

    PanelWindow(const MenuEvents& events, MenuStyle style, bool hold, bool visible);
    ~PanelWindow() override;
    void open(MenuNode root, POINT anchor, Placement placement, std::wstring query = {});
    bool searches() const { return edit_ != nullptr; }
    void append(std::wstring_view text);
    void takeKeys(HWND source);
    void update(MenuNode root) override;
    void release(POINT point, ULONGLONG time = GetTickCount64()) override;
    POINT anchor() const override { return anchor_; }

private:
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void tick() override;
    void render() override;
    AccessibleList accessible() const override;
    void invoke(int index) override;
    void rebuild(bool resetSelection);
    void applyPending();
    bool moved(POINT point) const;
    bool settled(ULONGLONG now) const { return now - rebuiltAt_ >= noticeTime; }
    void layoutWindow(Placement placement, bool first);
    void createEdit();
    void setQuery(std::wstring query);
    bool key(WPARAM key);
    void select(int dx, int dy);
    void choose(int index);
    void enter(const MenuPath& path);
    void back();
    void hoverAt(POINT client);
    void moveWindow(ULONGLONG now);
    void scroll(int rows);
    const MenuNode* row(int index) const;

    static constexpr UINT_PTR scrollTimer = 2;
    MenuStyle style_;
    MenuNode root_;
    MenuPath level_;
    PanelView view_;
    std::vector<MenuNode> nodes_;
    std::vector<MenuPath> paths_;
    std::optional<SearchIndex> index_;
    POINT anchor_{};
    ULONGLONG shownAt_ = 0, rebuiltAt_ = 0;
    RectF bounds_{};
    bool above_ = false;
    HWND edit_ = nullptr;
    HFONT font_ = nullptr;
    std::unique_ptr<Brush> brush_;
    EditHooks hooks_;
};

}
