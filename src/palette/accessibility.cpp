#include "accessibility.h"

#include <ole2.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <wrl/implements.h>

namespace mt::palette {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

struct Accessibility::Source {
    HWND window;
    Snapshot snapshot;
    Invoke invoke;
};

namespace {

using SourcePointer = std::shared_ptr<Accessibility::Source>;

class ItemProvider;

class ListProvider : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple,
    IRawElementProviderFragment, IRawElementProviderFragmentRoot, ISelectionProvider> {
public:
    explicit ListProvider(SourcePointer source) : source_(std::move(source)) {}

    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* out) override {
        *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    IFACEMETHODIMP GetPatternProvider(PATTERNID id, IUnknown** out) override {
        *out = nullptr;
        if (id == UIA_SelectionPatternId) return QueryInterface(IID_PPV_ARGS(out));
        return S_OK;
    }
    IFACEMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT* out) override {
        VariantInit(out);
        if (!source_->window) return UIA_E_ELEMENTNOTAVAILABLE;
        if (id == UIA_ControlTypePropertyId) {
            out->vt = VT_I4;
            out->lVal = UIA_ListControlTypeId;
        } else if (id == UIA_NamePropertyId) {
            out->vt = VT_BSTR;
            out->bstrVal = SysAllocString(source_->snapshot().name.c_str());
        } else if (id == UIA_IsKeyboardFocusablePropertyId) {
            out->vt = VT_BOOL;
            out->boolVal = VARIANT_TRUE;
        }
        return S_OK;
    }
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        return UiaHostProviderFromHwnd(source_->window, out);
    }
    IFACEMETHODIMP Navigate(NavigateDirection direction, IRawElementProviderFragment** out) override;
    IFACEMETHODIMP GetRuntimeId(SAFEARRAY** out) override {
        *out = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP get_BoundingRectangle(UiaRect* out) override {
        RECT rect{};
        GetWindowRect(source_->window, &rect);
        *out = {static_cast<double>(rect.left), static_cast<double>(rect.top),
            static_cast<double>(rect.right - rect.left), static_cast<double>(rect.bottom - rect.top)};
        return S_OK;
    }
    IFACEMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
        *out = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP SetFocus() override { return S_OK; }
    IFACEMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
        return QueryInterface(IID_PPV_ARGS(out));
    }
    IFACEMETHODIMP ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override;
    IFACEMETHODIMP GetFocus(IRawElementProviderFragment** out) override;
    IFACEMETHODIMP GetSelection(SAFEARRAY** out) override;
    IFACEMETHODIMP get_CanSelectMultiple(BOOL* out) override {
        *out = FALSE;
        return S_OK;
    }
    IFACEMETHODIMP get_IsSelectionRequired(BOOL* out) override {
        *out = FALSE;
        return S_OK;
    }

private:
    int selected() const {
        const auto list = source_->snapshot();
        for (std::size_t i = 0; i < list.items.size(); ++i) if (list.items[i].selected) return static_cast<int>(i);
        return -1;
    }
    SourcePointer source_;
};

class ItemProvider : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple,
    IRawElementProviderFragment, ISelectionItemProvider, IInvokeProvider, IExpandCollapseProvider> {
public:
    ItemProvider(SourcePointer source, int index) : source_(std::move(source)), index_(index) {}

    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* out) override {
        *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    IFACEMETHODIMP GetPatternProvider(PATTERNID id, IUnknown** out) override {
        *out = nullptr;
        if (id == UIA_SelectionItemPatternId) return QueryInterface(__uuidof(ISelectionItemProvider), reinterpret_cast<void**>(out));
        if (id == UIA_InvokePatternId) return QueryInterface(__uuidof(IInvokeProvider), reinterpret_cast<void**>(out));
        if (const auto entry = item(); id == UIA_ExpandCollapsePatternId && entry && entry->submenu) {
            return QueryInterface(__uuidof(IExpandCollapseProvider), reinterpret_cast<void**>(out));
        }
        return S_OK;
    }
    IFACEMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT* out) override {
        VariantInit(out);
        const auto entry = item();
        if (!entry) return UIA_E_ELEMENTNOTAVAILABLE;
        const auto text = [&](const std::wstring& content) {
            out->vt = VT_BSTR;
            out->bstrVal = SysAllocString(content.c_str());
        };
        const auto flag = [&](bool state) {
            out->vt = VT_BOOL;
            out->boolVal = state ? VARIANT_TRUE : VARIANT_FALSE;
        };
        if (id == UIA_NamePropertyId) text(entry->name);
        else if (id == UIA_HelpTextPropertyId) text(entry->help);
        else if (id == UIA_IsEnabledPropertyId) flag(entry->enabled);
        else if (id == UIA_HasKeyboardFocusPropertyId) flag(entry->selected);
        else if (id == UIA_IsKeyboardFocusablePropertyId || id == UIA_IsControlElementPropertyId ||
            id == UIA_IsContentElementPropertyId) flag(true);
        else if (id == UIA_ControlTypePropertyId) {
            out->vt = VT_I4;
            out->lVal = UIA_ListItemControlTypeId;
        }
        return S_OK;
    }
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        *out = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP Navigate(NavigateDirection direction, IRawElementProviderFragment** out) override {
        *out = nullptr;
        if (!source_->window) return UIA_E_ELEMENTNOTAVAILABLE;
        if (direction == NavigateDirection_Parent) {
            *out = Microsoft::WRL::Make<ListProvider>(source_).Detach();
            return S_OK;
        }
        const int next = direction == NavigateDirection_NextSibling ? index_ + 1 :
            direction == NavigateDirection_PreviousSibling ? index_ - 1 : -1;
        if (next >= 0 && next < static_cast<int>(source_->snapshot().items.size())) {
            *out = Microsoft::WRL::Make<ItemProvider>(source_, next).Detach();
        }
        return S_OK;
    }
    IFACEMETHODIMP GetRuntimeId(SAFEARRAY** out) override {
        const int id[] = {UiaAppendRuntimeId, index_};
        *out = SafeArrayCreateVector(VT_I4, 0, 2);
        if (!*out) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 2; ++i) SafeArrayPutElement(*out, &i, const_cast<int*>(&id[i]));
        return S_OK;
    }
    IFACEMETHODIMP get_BoundingRectangle(UiaRect* out) override {
        const auto entry = item();
        if (!entry) return UIA_E_ELEMENTNOTAVAILABLE;
        const auto& rect = entry->bounds;
        *out = {static_cast<double>(rect.left), static_cast<double>(rect.top),
            static_cast<double>(rect.right - rect.left), static_cast<double>(rect.bottom - rect.top)};
        return S_OK;
    }
    IFACEMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
        *out = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP SetFocus() override { return S_OK; }
    IFACEMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
        *out = Microsoft::WRL::Make<ListProvider>(source_).Detach();
        return S_OK;
    }
    IFACEMETHODIMP Select() override { return UIA_E_INVALIDOPERATION; }
    IFACEMETHODIMP AddToSelection() override { return UIA_E_INVALIDOPERATION; }
    IFACEMETHODIMP RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    IFACEMETHODIMP get_IsSelected(BOOL* out) override {
        const auto entry = item();
        *out = entry && entry->selected;
        return S_OK;
    }
    IFACEMETHODIMP get_SelectionContainer(IRawElementProviderSimple** out) override {
        *out = Microsoft::WRL::Make<ListProvider>(source_).Detach();
        return S_OK;
    }
    IFACEMETHODIMP Invoke() override {
        const auto entry = item();
        if (!entry) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!entry->enabled) return UIA_E_ELEMENTNOTENABLED;
        source_->invoke(index_, false);
        return S_OK;
    }
    IFACEMETHODIMP Expand() override {
        const auto entry = item();
        if (!entry) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!entry->submenu) return UIA_E_INVALIDOPERATION;
        if (!entry->expanded) source_->invoke(index_, false);
        return S_OK;
    }
    IFACEMETHODIMP Collapse() override {
        const auto entry = item();
        if (!entry) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!entry->submenu) return UIA_E_INVALIDOPERATION;
        if (entry->expanded) source_->invoke(index_, true);
        return S_OK;
    }
    IFACEMETHODIMP get_ExpandCollapseState(ExpandCollapseState* out) override {
        const auto entry = item();
        if (!entry) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = !entry->submenu ? ExpandCollapseState_LeafNode :
            entry->expanded ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
        return S_OK;
    }

private:
    std::optional<AccessibleItem> item() const {
        if (!source_->window) return std::nullopt;
        auto list = source_->snapshot();
        if (index_ < 0 || index_ >= static_cast<int>(list.items.size())) return std::nullopt;
        return std::move(list.items[static_cast<std::size_t>(index_)]);
    }
    SourcePointer source_;
    int index_;
};

IFACEMETHODIMP ListProvider::Navigate(NavigateDirection direction, IRawElementProviderFragment** out) {
    *out = nullptr;
    if (!source_->window) return UIA_E_ELEMENTNOTAVAILABLE;
    const int count = static_cast<int>(source_->snapshot().items.size());
    if (count && (direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild)) {
        *out = Microsoft::WRL::Make<ItemProvider>(source_, direction == NavigateDirection_FirstChild ? 0 : count - 1).Detach();
    }
    return S_OK;
}

IFACEMETHODIMP ListProvider::ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) {
    *out = nullptr;
    if (!source_->window) return UIA_E_ELEMENTNOTAVAILABLE;
    const auto list = source_->snapshot();
    const POINT point{static_cast<LONG>(x), static_cast<LONG>(y)};
    for (std::size_t i = 0; i < list.items.size(); ++i) {
        if (!PtInRect(&list.items[i].bounds, point)) continue;
        *out = Microsoft::WRL::Make<ItemProvider>(source_, static_cast<int>(i)).Detach();
        return S_OK;
    }
    return QueryInterface(IID_PPV_ARGS(out));
}

IFACEMETHODIMP ListProvider::GetFocus(IRawElementProviderFragment** out) {
    *out = nullptr;
    if (!source_->window) return UIA_E_ELEMENTNOTAVAILABLE;
    if (const int index = selected(); index >= 0) *out = Microsoft::WRL::Make<ItemProvider>(source_, index).Detach();
    return S_OK;
}

IFACEMETHODIMP ListProvider::GetSelection(SAFEARRAY** out) {
    *out = nullptr;
    if (!source_->window) return UIA_E_ELEMENTNOTAVAILABLE;
    const int index = selected();
    *out = SafeArrayCreateVector(VT_UNKNOWN, 0, index >= 0 ? 1 : 0);
    if (!*out) return E_OUTOFMEMORY;
    if (index < 0) return S_OK;
    const auto item = Microsoft::WRL::Make<ItemProvider>(source_, index);
    LONG position = 0;
    return SafeArrayPutElement(*out, &position, static_cast<IRawElementProviderSimple*>(item.Get()));
}

}

Accessibility::Accessibility(HWND window, Snapshot snapshot, Invoke invoke)
    : source_(new Source{window, std::move(snapshot), std::move(invoke)}) {}

Accessibility::~Accessibility() { source_->window = nullptr; }

LRESULT Accessibility::provide(WPARAM wParam, LPARAM lParam) {
    if (static_cast<long>(lParam) != static_cast<long>(UiaRootObjectId)) return DefWindowProcW(source_->window, WM_GETOBJECT, wParam, lParam);
    const auto provider = Microsoft::WRL::Make<ListProvider>(source_);
    return UiaReturnRawElementProvider(source_->window, wParam, lParam, provider.Get());
}

void Accessibility::selectionChanged(int index) {
    if (index < 0 || !GetModuleHandleW(L"uiautomationcore.dll") || !UiaClientsAreListening()) return;
    const auto provider = Microsoft::WRL::Make<ItemProvider>(source_, index);
    UiaRaiseAutomationEvent(provider.Get(), UIA_SelectionItem_ElementSelectedEventId);
    UiaRaiseAutomationEvent(provider.Get(), UIA_AutomationFocusChangedEventId);
}

}
