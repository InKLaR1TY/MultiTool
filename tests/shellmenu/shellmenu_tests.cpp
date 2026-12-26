#include "test.h"
#include "registry_root.h"
#include "shellmenu.h"
#include "shared/json.h"
#include "shared/paths.h"
#include "shared/win_handle.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>
#include <utility>

using namespace mt;

namespace {

std::wstring readString(HKEY root, const std::wstring& path, const wchar_t* value) {
    DWORD bytes = 0;
    MT_EQ(RegGetValueW(root, path.c_str(), value, RRF_RT_REG_SZ, nullptr, nullptr, &bytes), ERROR_SUCCESS);
    std::wstring text(bytes / sizeof(wchar_t), L'\0');
    MT_EQ(RegGetValueW(root, path.c_str(), value, RRF_RT_REG_SZ, nullptr, text.data(), &bytes), ERROR_SUCCESS);
    text.resize(bytes / sizeof(wchar_t) - 1);
    return text;
}

template<class Interface>
struct ReleaseCom {
    void operator()(Interface* object) const { if (object) object->Release(); }
};

template<class Interface>
using ComPtr = std::unique_ptr<Interface, ReleaseCom<Interface>>;

std::vector<bool> userRegistration() {
    const auto present = [](const std::wstring& path) {
        HKEY key = nullptr;
        const bool found = RegOpenKeyExW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + path).c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS;
        if (key) RegCloseKey(key);
        return found;
    };
    std::vector<bool> result{present(L"AllFilesystemObjects\\shell\\MultiTool")};
    for (const auto& verb : shellVerbs()) {
        wchar_t name[39]{};
        MT_CHECK(StringFromGUID2(verb.clsid, name, static_cast<int>(std::size(name))));
        result.push_back(present(std::wstring(L"CLSID\\") + name));
    }
    return result;
}

const auto initialRegistration = userRegistration();

ComPtr<IDataObject> fileObject(const std::vector<std::wstring>& files) {
    IDataObject* object = nullptr;
    MT_EQ(SHCreateDataObject(nullptr, 0, nullptr, nullptr, IID_PPV_ARGS(&object)), S_OK);
    ComPtr<IDataObject> result(object);
    std::wstring names;
    for (const auto& file : files) {
        names += file;
        names += L'\0';
    }
    names += L'\0';
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + names.size() * sizeof(wchar_t));
    MT_CHECK(memory);
    auto* header = static_cast<DROPFILES*>(GlobalLock(memory));
    MT_CHECK(header);
    header->pFiles = sizeof(DROPFILES);
    header->fWide = TRUE;
    std::memcpy(header + 1, names.data(), names.size() * sizeof(wchar_t));
    GlobalUnlock(memory);
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    medium.tymed = TYMED_HGLOBAL;
    medium.hGlobal = memory;
    const auto stored = result->SetData(&format, &medium, TRUE);
    if (FAILED(stored)) GlobalFree(memory);
    MT_EQ(stored, S_OK);
    return result;
}

template<class Create>
auto retryActivation(Create create) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    auto result = create();
    while (!result && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        result = create();
    }
    MT_CHECK(result);
    return result;
}

ComPtr<IDropTarget> connect(REFCLSID clsid) {
    return retryActivation([&] {
        IDropTarget* target = nullptr;
        CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&target));
        return ComPtr<IDropTarget>(target);
    });
}

HRESULT dropFiles(IDropTarget& target, const std::vector<std::wstring>& files) {
    DWORD effect = DROPEFFECT_COPY;
    return target.Drop(fileObject(files).get(), 0, {}, &effect);
}

struct Apartment {
    Apartment() { MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))); }
    ~Apartment() { CoUninitialize(); }
};

struct TestServer {
    CLSID clsid{};
    std::atomic<bool> finished = false;
    HRESULT result = E_PENDING;
    std::jthread thread;

    TestServer(DropFiles receive, ServerLimits limits) {
        MT_EQ(CoCreateGuid(&clsid), S_OK);
        thread = std::jthread([this, receive = std::move(receive), limits] {
            result = serveDropTarget(clsid, receive, limits);
            finished = true;
        });
    }

    HRESULT join() {
        thread.join();
        return result;
    }
};

struct TemporaryDirectory {
    std::filesystem::path path;

    TemporaryDirectory() {
        GUID guid{};
        wchar_t name[39]{};
        MT_EQ(CoCreateGuid(&guid), S_OK);
        MT_CHECK(StringFromGUID2(guid, name, static_cast<int>(std::size(name))));
        path = std::filesystem::absolute(std::wstring(L"Оболочка ") + name);
        std::filesystem::create_directory(path);
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

}

MT_TEST(shell_install_is_idempotent_and_remove_leaves_the_redirected_root_clean) {
    RegistryRoot root;
    const std::filesystem::path executable = L"C:\\Тестовая папка\\mt-shell.exe";
    const std::wstring menu = L"AllFilesystemObjects\\shell\\MultiTool";
    const std::wstring children = menu + L"\\ExtendedSubCommandsKey\\shell";
    const std::wstring formats = children + L"\\01.convert\\ExtendedSubCommandsKey\\shell";
    MT_EQ(shellMenuState(root.key, executable), ShellMenuState::NotInstalled);
    MT_EQ(removeShellMenu(root.key), ERROR_SUCCESS);
    MT_EQ(installShellMenu(root.key, L"mt-shell.exe", "en"), ERROR_INVALID_NAME);

    MT_EQ(installShellMenu(root.key, executable, "en"), ERROR_SUCCESS);
    MT_EQ(installShellMenu(root.key, executable, "en"), ERROR_SUCCESS);
    MT_EQ(shellMenuState(root.key, executable), ShellMenuState::Installed);
    MT_EQ(readString(root.key, menu, L"MUIVerb"), L"MultiTool");
    MT_EQ(readString(root.key, children + L"\\01.convert", L"MUIVerb"), L"Convert");

    std::vector<std::wstring> classes;
    for (const auto& verb : shellVerbs()) {
        const auto path = (verb.format ? formats : children) + L"\\" + verb.id;
        MT_EQ(readString(root.key, path, L"MultiSelectModel"), L"Player");
        const auto clsid = readString(root.key, path + L"\\DropTarget", L"CLSID");
        MT_CHECK(std::find(classes.begin(), classes.end(), clsid) == classes.end());
        classes.push_back(clsid);
        const auto server = L"CLSID\\" + clsid + L"\\LocalServer32";
        MT_EQ(readString(root.key, server, nullptr), L"\"" + executable.native() + L"\" --drop-target " + verb.id);
        MT_EQ(readString(root.key, server, L"ServerExecutable"), executable.native());
    }
    MT_EQ(classes.size(), 10u);
    MT_EQ(installShellMenu(root.key, executable, "ru"), ERROR_SUCCESS);
    MT_EQ(readString(root.key, children + L"\\01.convert", L"MUIVerb"), L"Конвертировать");
    MT_EQ(removeShellMenu(root.key), ERROR_SUCCESS);
    MT_EQ(removeShellMenu(root.key), ERROR_SUCCESS);
    MT_EQ(shellMenuState(root.key, executable), ShellMenuState::NotInstalled);
    for (const auto& clsid : classes) {
        const auto server = L"CLSID\\" + clsid + L"\\LocalServer32";
        MT_EQ(RegGetValueW(root.key, server.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, nullptr, nullptr), ERROR_FILE_NOT_FOUND);
    }
    root.close();
    MT_CHECK(!std::filesystem::exists(root.path));
    MT_CHECK(!std::filesystem::exists(root.path.native() + L".LOG1"));
    MT_CHECK(!std::filesystem::exists(root.path.native() + L".LOG2"));
}

MT_TEST(drop_target_dispatches_one_unicode_batch_of_500_paths) {
    MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    std::vector<std::wstring> expected;
    for (int index = 0; index < 500; ++index) {
        expected.push_back(L"C:\\Папка с пробелом\\файл " + std::to_wstring(index) + L".png");
    }
    const auto input = fileObject(expected);

    int drops = 0;
    std::vector<std::wstring> actual;
    std::unique_ptr<IDropTarget, ReleaseCom<IDropTarget>> target(createDropTarget([&](auto files) {
        ++drops;
        actual = std::move(files);
    }));
    DWORD effect = DROPEFFECT_COPY;
    MT_EQ(target->DragEnter(input.get(), 0, {}, &effect), S_OK);
    MT_EQ(effect, static_cast<DWORD>(DROPEFFECT_COPY));
    MT_EQ(target->Drop(input.get(), 0, {}, &effect), S_OK);
    MT_EQ(effect, static_cast<DWORD>(DROPEFFECT_COPY));
    MT_EQ(drops, 1);
    MT_EQ(actual, expected);
    MT_EQ(target->Drop(nullptr, 0, {}, &effect), E_INVALIDARG);
    MT_EQ(effect, static_cast<DWORD>(DROPEFFECT_NONE));
    MT_EQ(drops, 1);
}

MT_TEST(shell_state_tells_this_copy_from_another_one) {
    RegistryRoot root;
    const std::filesystem::path here = L"C:\\Тестовая папка\\mt-shell.exe";
    const std::filesystem::path there = L"D:\\Old\\mt-shell.exe";
    MT_EQ(installShellMenu(root.key, there, "en"), ERROR_SUCCESS);
    MT_EQ(shellMenuState(root.key, here), ShellMenuState::InstalledElsewhere);
    MT_EQ(shellMenuState(root.key, L"d:\\old\\MT-SHELL.EXE"), ShellMenuState::Installed);
    MT_EQ(installShellMenu(root.key, here, "en"), ERROR_SUCCESS);
    MT_EQ(shellMenuState(root.key, here), ShellMenuState::Installed);

    wchar_t clsid[39]{};
    MT_CHECK(StringFromGUID2(shellVerbs().front().clsid, clsid, static_cast<int>(std::size(clsid))));
    const auto server = std::wstring(L"CLSID\\") + clsid + L"\\LocalServer32";
    const wchar_t broken[] = L"mt.exe";
    MT_EQ(RegSetKeyValueW(root.key, server.c_str(), nullptr, REG_SZ, broken, sizeof(broken)), ERROR_SUCCESS);
    MT_EQ(shellMenuState(root.key, here), ShellMenuState::NotInstalled);
}

MT_TEST(installed_query_compares_with_the_executable_next_to_this_program) {
    RegistryRoot root;
    HKEY classes = nullptr;
    MT_EQ(RegCreateKeyExW(root.key, L"Software\\Classes", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &classes, nullptr), ERROR_SUCCESS);
    struct Close { HKEY key; ~Close() { RegCloseKey(key); } } close{classes};
    MT_EQ(RegOverridePredefKey(HKEY_CURRENT_USER, root.key), ERROR_SUCCESS);
    struct Restore { ~Restore() { RegOverridePredefKey(HKEY_CURRENT_USER, nullptr); } } restore;
    MT_CHECK(!isShellMenuInstalled());
    MT_EQ(installShellMenu(classes, shellMenuExecutable(), "en"), ERROR_SUCCESS);
    MT_CHECK(isShellMenuInstalled());
    MT_EQ(shellMenuState(), ShellMenuState::Installed);
    MT_EQ(installShellMenu(classes, L"D:\\Old\\mt-shell.exe", "en"), ERROR_SUCCESS);
    MT_CHECK(!isShellMenuInstalled());
    MT_EQ(shellMenuState(), ShellMenuState::InstalledElsewhere);
}

MT_TEST(registered_server_is_a_gui_program) {
    const auto image = readFile(shellMenuExecutable());
    MT_CHECK(image && image->size() > sizeof(IMAGE_DOS_HEADER));
    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, image->data(), sizeof(dos));
    MT_CHECK(image->size() > dos.e_lfanew + sizeof(IMAGE_NT_HEADERS64));
    IMAGE_NT_HEADERS64 header{};
    std::memcpy(&header, image->data() + dos.e_lfanew, sizeof(header));
    MT_EQ(header.OptionalHeader.Subsystem, IMAGE_SUBSYSTEM_WINDOWS_GUI);
}

MT_TEST(local_server_unloads_after_idle) {
    using namespace std::chrono_literals;
    Apartment apartment;
    TestServer server([](auto) {}, {1500ms, 10s});
    MT_EQ(connect(server.clsid)->DragLeave(), S_OK);
    const auto released = std::chrono::steady_clock::now();
    MT_EQ(server.join(), S_OK);
    const auto elapsed = std::chrono::steady_clock::now() - released;
    MT_CHECK(elapsed >= 1400ms && elapsed < 8s);
}

MT_TEST(live_object_keeps_the_server_until_release) {
    using namespace std::chrono_literals;
    Apartment apartment;
    TestServer server([](auto) {}, {2000ms, 20s});
    auto target = connect(server.clsid);
    std::this_thread::sleep_for(3s);
    MT_CHECK(!server.finished);
    MT_EQ(target->DragLeave(), S_OK);
    target.reset();
    MT_EQ(server.join(), S_OK);
}

MT_TEST(server_lock_keeps_the_server_until_unlock) {
    using namespace std::chrono_literals;
    Apartment apartment;
    TestServer server([](auto) {}, {2000ms, 20s});
    auto factory = retryActivation([&] {
        IClassFactory* result = nullptr;
        CoGetClassObject(server.clsid, CLSCTX_LOCAL_SERVER, nullptr, IID_PPV_ARGS(&result));
        return ComPtr<IClassFactory>(result);
    });
    MT_EQ(factory->LockServer(TRUE), S_OK);
    std::this_thread::sleep_for(3s);
    MT_CHECK(!server.finished);
    MT_EQ(factory->LockServer(FALSE), S_OK);
    factory.reset();
    MT_EQ(server.join(), S_OK);
}

MT_TEST(abandoned_object_cannot_hold_the_server_forever) {
    using namespace std::chrono_literals;
    Apartment apartment;
    TestServer server([](auto) {}, {2000ms, 600ms});
    const auto target = connect(server.clsid);
    MT_EQ(server.join(), S_OK);
    MT_CHECK(FAILED(target->DragLeave()));
}

MT_TEST(queued_batches_finish_in_order_before_the_server_exits) {
    using namespace std::chrono_literals;
    Apartment apartment;
    std::vector<std::wstring> received;
    std::thread::id worker;
    TestServer server([&](auto files) {
        worker = std::this_thread::get_id();
        std::this_thread::sleep_for(1500ms);
        received.push_back(files.front());
    }, {2000ms, 10s});
    {
        const auto target = connect(server.clsid);
        const auto before = std::chrono::steady_clock::now();
        MT_EQ(dropFiles(*target, {L"C:\\1"}), S_OK);
        MT_EQ(dropFiles(*target, {L"C:\\2"}), S_OK);
        MT_EQ(dropFiles(*target, {L"C:\\3"}), S_OK);
        MT_CHECK(std::chrono::steady_clock::now() - before < 1200ms);
    }
    const auto apartmentThread = server.thread.get_id();
    MT_EQ(server.join(), S_OK);
    MT_EQ(received, (std::vector<std::wstring>{L"C:\\1", L"C:\\2", L"C:\\3"}));
    MT_CHECK(worker != apartmentThread);
}

MT_TEST(failed_batch_is_reported_and_does_not_stop_the_next_one) {
    using namespace std::chrono_literals;
    Apartment apartment;
    int received = 0;
    TestServer server([&](auto) {
        if (++received == 1) throw std::runtime_error("receive");
    }, {2000ms, 10s});
    {
        const auto target = connect(server.clsid);
        MT_EQ(dropFiles(*target, {L"C:\\1"}), S_OK);
        MT_EQ(dropFiles(*target, {L"C:\\2"}), S_OK);
    }
    MT_EQ(server.join(), E_FAIL);
    MT_EQ(received, 2);
}

MT_TEST(busy_clipboard_is_retried_for_a_bounded_time) {
    using namespace std::chrono_literals;
    int attempts = 0;
    MT_CHECK(openClipboardWithRetry(nullptr, [&](HWND) { return ++attempts == 4; }));
    MT_EQ(attempts, 4);
    const auto before = std::chrono::steady_clock::now();
    MT_CHECK(!openClipboardWithRetry(nullptr, [](HWND) { return false; }));
    const auto elapsed = std::chrono::steady_clock::now() - before;
    MT_CHECK(elapsed >= 200ms && elapsed < 5s);
}

MT_TEST(clipboard_copy_waits_for_another_program_in_a_private_window_station) {
    using namespace std::chrono_literals;
    const WinHandle turn(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Platform.Tests"));
    MT_CHECK(turn);
    const auto acquired = WaitForSingleObject(turn.get(), 600000);
    MT_CHECK(acquired == WAIT_OBJECT_0 || acquired == WAIT_ABANDONED);
    struct ReleaseTurn { HANDLE mutex; ~ReleaseTurn() { ReleaseMutex(mutex); } } releaseTurn{turn.get()};
    const auto original = GetProcessWindowStation();
    const auto station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    MT_CHECK(station);
    struct Restore {
        HWINSTA original;
        HWINSTA station;
        ~Restore() {
            SetProcessWindowStation(original);
            CloseWindowStation(station);
        }
    } restore{original, station};
    MT_CHECK(SetProcessWindowStation(station) && GetProcessWindowStation() == station);
    const auto desktop = CreateDesktopW(L"MultiToolTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    MT_CHECK(desktop);
    struct Close { HDESK desktop; ~Close() { CloseDesktop(desktop); } } close{desktop};

    std::atomic<bool> held = false;
    bool copied = false;
    std::wstring text;
    std::jthread holder([&] {
        if (SetThreadDesktop(desktop) && OpenClipboard(nullptr)) {
            held = true;
            std::this_thread::sleep_for(80ms);
            CloseClipboard();
        }
    });
    std::jthread writer([&] {
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!held && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
        if (!held || !SetThreadDesktop(desktop)) return;
        copied = copyTextToClipboard("C:\\Папка\\файл.png");
        if (!OpenClipboard(nullptr)) return;
        if (const auto memory = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* value = static_cast<const wchar_t*>(GlobalLock(memory))) text = value;
            GlobalUnlock(memory);
        }
        CloseClipboard();
    });
    holder.join();
    writer.join();
    MT_CHECK(held);
    MT_CHECK(copied);
    MT_EQ(text, L"C:\\Папка\\файл.png");
}

MT_TEST(registered_command_serves_explorer_without_touching_the_registry) {
    using namespace std::chrono_literals;
    Apartment apartment;
    TemporaryDirectory directory;
    const auto source = executableDir();
    const auto executable = directory.path / L"mt-shell.exe";
    std::filesystem::copy_file(source / L"mt-shell.exe", executable);
    std::filesystem::copy_file(source / L"mt_test_shell_worker.exe", directory.path / L"mt-worker.exe");
    std::filesystem::copy(source / L"assets", directory.path / L"assets", std::filesystem::copy_options::recursive);

    const auto& verb = shellVerbs()[1];
    wchar_t clsid[39]{};
    MT_CHECK(StringFromGUID2(verb.clsid, clsid, static_cast<int>(std::size(clsid))));
    CLSID single{};
    wchar_t own[39]{};
    MT_EQ(CoCreateGuid(&single), S_OK);
    MT_CHECK(StringFromGUID2(single, own, static_cast<int>(std::size(own))));
    std::wstring application;
    std::wstring command;
    {
        RegistryRoot root;
        MT_EQ(installShellMenu(root.key, executable, "en"), ERROR_SUCCESS);
        const auto server = std::wstring(L"CLSID\\") + clsid + L"\\LocalServer32";
        application = readString(root.key, server, L"ServerExecutable");
        command = readString(root.key, server, nullptr) + L" -Embedding " + own;
    }

    std::vector<std::wstring> files;
    for (int index = 0; index < 500; ++index) {
        files.push_back((directory.path / (L"фото " + std::to_wstring(index) + L".png")).native());
        MT_CHECK(writeFileAtomic(files.back(), "png"));
    }

    const auto data = directory.path / L"data";
    MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", data.c_str()));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION information{};
    const auto started = std::chrono::steady_clock::now();
    const bool created = CreateProcessW(application.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
        nullptr, nullptr, &startup, &information) != FALSE;
    SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr);
    MT_CHECK(created);
    CloseHandle(information.hThread);
    const WinHandle process(information.hProcess);
    struct Stop {
        HANDLE process;
        ~Stop() {
            if (WaitForSingleObject(process, 0) != WAIT_TIMEOUT) return;
            TerminateProcess(process, 1);
            WaitForSingleObject(process, 5000);
        }
    } stop{process.get()};

    {
        const auto target = connect(single);
        std::cout << "mt-shell ready in "
            << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() << " ms\n";
        MT_EQ(dropFiles(*target, files), S_OK);
    }
    MT_EQ(WaitForSingleObject(process.get(), 15000), WAIT_OBJECT_0);
    DWORD code = 1;
    MT_CHECK(GetExitCodeProcess(process.get(), &code));
    MT_EQ(code, 0u);

    std::vector<std::filesystem::path> jobs;
    for (const auto& entry : std::filesystem::directory_iterator(data / L"jobs")) jobs.push_back(entry.path());
    MT_EQ(jobs.size(), 1u);
    const auto content = readFile(jobs.front());
    MT_CHECK(content);
    const auto job = parseJson(*content);
    MT_CHECK(job);
    MT_EQ((*job)["action"].asString(), "file.convert");
    MT_EQ((*job)["params"]["to"].asString(), "jpg");
    MT_EQ((*job)["files"].asArray().size(), 500u);
    MT_CHECK((*job)["files"].asArray().back().asString().ends_with("фото 499.png"));
}

MT_TEST(review_server_answers_explorer_while_a_file_batch_is_processed) {
    using namespace std::chrono_literals;
    CLSID clsid{};
    MT_EQ(CoCreateGuid(&clsid), S_OK);
    MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    std::jthread server([&] {
        serveDropTarget(clsid, [](auto) { std::this_thread::sleep_for(3s); });
    });
    const auto connect = [&] {
        IDropTarget* target = nullptr;
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&target))) &&
               std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(25ms);
        return std::unique_ptr<IDropTarget, ReleaseCom<IDropTarget>>(target);
    };
    const auto first = connect();
    MT_CHECK(first);
    IDataObject* object = nullptr;
    MT_EQ(SHCreateDataObject(nullptr, 0, nullptr, nullptr, IID_PPV_ARGS(&object)), S_OK);
    const std::unique_ptr<IDataObject, ReleaseCom<IDataObject>> input(object);
    const std::wstring name(L"C:\\a.png\0", 9);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + (name.size() + 1) * sizeof(wchar_t));
    MT_CHECK(memory);
    auto* header = static_cast<DROPFILES*>(GlobalLock(memory));
    header->pFiles = sizeof(DROPFILES);
    header->fWide = TRUE;
    std::memcpy(header + 1, name.data(), name.size() * sizeof(wchar_t));
    GlobalUnlock(memory);
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    medium.tymed = TYMED_HGLOBAL;
    medium.hGlobal = memory;
    MT_EQ(input->SetData(&format, &medium, TRUE), S_OK);
    DWORD effect = DROPEFFECT_COPY;
    MT_EQ(first->Drop(input.get(), 0, {}, &effect), S_OK);
    std::this_thread::sleep_for(200ms);
    const auto before = std::chrono::steady_clock::now();
    const auto second = connect();
    MT_CHECK(second);
    MT_CHECK(std::chrono::steady_clock::now() - before < 1s);
}

MT_TEST(tests_leave_the_user_registration_unchanged) {
    MT_EQ(userRegistration(), initialRegistration);
}
