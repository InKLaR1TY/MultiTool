#include "shellmenu.h"
#include "shared/win_handle.h"

#include <shellapi.h>
#include <objbase.h>

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <thread>

namespace mt {
namespace {

FORMATETC fileFormat() {
    return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

class DropTarget final : public IDropTarget {
public:
    explicit DropTarget(DropFiles receive) : receive_(std::move(receive)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDropTarget) return E_NOINTERFACE;
        *out = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --references_;
        if (!count) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* object, DWORD, POINTL, DWORD* effect) override {
        auto format = fileFormat();
        accepting_ = object && object->QueryGetData(&format) == S_OK;
        return DragOver(0, {}, effect);
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        if (!effect) return E_POINTER;
        *effect &= accepting_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override {
        accepting_ = false;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* object, DWORD, POINTL, DWORD* effect) override {
        if (!effect) return E_POINTER;
        *effect = DROPEFFECT_NONE;
        if (!object) return E_INVALIDARG;
        auto format = fileFormat();
        STGMEDIUM medium{};
        const auto result = object->GetData(&format, &medium);
        if (FAILED(result)) return result;
        struct ReleaseMedium {
            STGMEDIUM& medium;
            ~ReleaseMedium() { ReleaseStgMedium(&medium); }
        } release{medium};
        if (medium.tymed != TYMED_HGLOBAL || !medium.hGlobal) return DV_E_TYMED;
        try {
            const auto drop = static_cast<HDROP>(medium.hGlobal);
            const UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
            if (!count) return DV_E_FORMATETC;
            std::vector<std::wstring> files;
            files.reserve(count);
            for (UINT index = 0; index < count; ++index) {
                const UINT length = DragQueryFileW(drop, index, nullptr, 0);
                if (!length) return DV_E_FORMATETC;
                std::wstring file(static_cast<std::size_t>(length) + 1, L'\0');
                if (DragQueryFileW(drop, index, file.data(), length + 1) != length) return DV_E_FORMATETC;
                file.resize(length);
                files.push_back(std::move(file));
            }
            receive_(std::move(files));
            *effect = DROPEFFECT_COPY;
            return S_OK;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
    }

private:
    DropFiles receive_;
    ULONG references_ = 1;
    bool accepting_ = false;
};

using Clock = std::chrono::steady_clock;

class ServerState {
public:
    explicit ServerState(ServerLimits limits)
        : limits_(limits), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}

    HANDLE wake() const { return wake_.get(); }

    void addObject() { change(objects_, true); }
    void removeObject() { change(objects_, false); }
    void lock(bool locked) { change(locks_, locked); }

    void push(std::vector<std::wstring> files) {
        {
            const std::lock_guard guard(mutex_);
            pending_.push_back(std::move(files));
            lastActivity_ = Clock::now();
        }
        ready_.notify_one();
    }

    void stop() {
        {
            const std::lock_guard guard(mutex_);
            stopping_ = true;
        }
        ready_.notify_one();
    }

    void process(const DropFiles& receive) {
        std::unique_lock guard(mutex_);
        for (;;) {
            ready_.wait(guard, [this] { return stopping_ || !pending_.empty(); });
            if (pending_.empty()) return;
            auto files = std::move(pending_.front());
            pending_.pop_front();
            processing_ = true;
            guard.unlock();
            const bool received = deliver(receive, std::move(files));
            guard.lock();
            processing_ = false;
            failed_ |= !received;
            lastActivity_ = Clock::now();
            SetEvent(wake_.get());
        }
    }

    DWORD waitTime(bool accepting) {
        const std::lock_guard guard(mutex_);
        if (processing_ || !pending_.empty()) return INFINITE;
        const auto limit = objects_ || locks_ ? limits_.abandoned : accepting ? limits_.idle : std::chrono::milliseconds{};
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(limit - (Clock::now() - lastActivity_)).count();
        return left > 0 ? static_cast<DWORD>(left) : 0;
    }

    bool failed() {
        const std::lock_guard guard(mutex_);
        return failed_;
    }

private:
    static bool deliver(const DropFiles& receive, std::vector<std::wstring> files) {
        const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        bool received = true;
        try {
            receive(std::move(files));
        } catch (...) {
            received = false;
        }
        if (SUCCEEDED(initialized)) CoUninitialize();
        return received;
    }

    void change(ULONG& count, bool increase) {
        const std::lock_guard guard(mutex_);
        if (increase) ++count;
        else if (count) --count;
        lastActivity_ = Clock::now();
    }

    const ServerLimits limits_;
    const WinHandle wake_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::vector<std::wstring>> pending_;
    Clock::time_point lastActivity_ = Clock::now();
    ULONG objects_ = 0;
    ULONG locks_ = 0;
    bool processing_ = false;
    bool stopping_ = false;
    bool failed_ = false;
};

class ObjectLease {
public:
    explicit ObjectLease(std::shared_ptr<ServerState> state) : state_(std::move(state)) { state_->addObject(); }
    ~ObjectLease() { state_->removeObject(); }
    ObjectLease(const ObjectLease&) = delete;
    ObjectLease& operator=(const ObjectLease&) = delete;

    void push(std::vector<std::wstring> files) const { state_->push(std::move(files)); }

private:
    std::shared_ptr<ServerState> state_;
};

class Factory final : public IClassFactory {
public:
    explicit Factory(std::shared_ptr<ServerState> state) : state_(std::move(state)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IClassFactory) return E_NOINTERFACE;
        *out = static_cast<IClassFactory*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override { return --references_; }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        try {
            auto* target = createDropTarget([lease = std::make_shared<ObjectLease>(state_)](std::vector<std::wstring> files) {
                lease->push(std::move(files));
            });
            const auto result = target->QueryInterface(iid, out);
            target->Release();
            return result;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        state_->lock(lock != FALSE);
        return S_OK;
    }

private:
    std::shared_ptr<ServerState> state_;
    ULONG references_ = 1;
};

class Registration {
public:
    ~Registration() { revoke(); }

    HRESULT add(REFCLSID clsid, IUnknown* factory) {
        const auto result = CoRegisterClassObject(clsid, factory, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &token_);
        active_ = SUCCEEDED(result);
        return result;
    }

    void revoke() {
        if (std::exchange(active_, false)) CoRevokeClassObject(token_);
    }

    bool active() const { return active_; }

private:
    DWORD token_ = 0;
    bool active_ = false;
};

HRESULT pumpUntilUnused(ServerState& state, Registration& registration) {
    for (;;) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return S_OK;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        const auto wait = state.waitTime(registration.active());
        if (!wait) {
            if (!registration.active()) return S_OK;
            registration.revoke();
            continue;
        }
        const HANDLE wake = state.wake();
        if (MsgWaitForMultipleObjectsEx(1, &wake, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED) {
            return HRESULT_FROM_WIN32(GetLastError());
        }
    }
}

HRESULT serve(REFCLSID clsid, const DropFiles& receive, const std::shared_ptr<ServerState>& state, Factory& factory) {
    std::jthread worker([&] { state->process(receive); });
    struct Stop {
        ServerState& state;
        ~Stop() { state.stop(); }
    } stop{*state};
    Registration registration;
    const auto registered = registration.add(clsid, &factory);
    return FAILED(registered) ? registered : pumpUntilUnused(*state, registration);
}

}

IDropTarget* createDropTarget(DropFiles receive) {
    return new DropTarget(std::move(receive));
}

HRESULT serveDropTarget(REFCLSID clsid, DropFiles receive, ServerLimits limits) {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(initialized)) return initialized;
    try {
        const auto state = std::make_shared<ServerState>(limits);
        Factory factory(state);
        struct Uninitialize {
            ~Uninitialize() { CoUninitialize(); }
        } uninitialize;
        if (!state->wake()) return HRESULT_FROM_WIN32(GetLastError());
        const auto result = serve(clsid, receive, state, factory);
        return SUCCEEDED(result) && state->failed() ? E_FAIL : result;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (const std::exception&) {
        return E_FAIL;
    }
}

}
