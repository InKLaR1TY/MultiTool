#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <optional>
#include <vector>

namespace mt::palette {

struct AccessibleItem {
    std::wstring name, help;
    RECT bounds{};
    bool enabled = true, selected = false, submenu = false, expanded = false;
};

struct AccessibleList {
    std::wstring name;
    std::vector<AccessibleItem> items;
};

class Accessibility {
public:
    using Snapshot = std::function<AccessibleList()>;
    using Invoke = std::function<void(int index, bool collapse)>;

    Accessibility(HWND window, Snapshot snapshot, Invoke invoke);
    ~Accessibility();
    LRESULT provide(WPARAM wParam, LPARAM lParam);
    void selectionChanged(int index);

    struct Source;

private:
    std::shared_ptr<Source> source_;
};

}
