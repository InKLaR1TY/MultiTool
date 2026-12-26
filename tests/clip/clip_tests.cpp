#include "clip/board.h"
#include "screen/image.h"
#include "shared/paths.h"
#include "test.h"

#include <objbase.h>

#include <algorithm>
#include <exception>
#include <functional>
#include <thread>

using namespace mt;
using namespace mt::clip;

namespace {

struct Apartment {
    Apartment() { static_cast<void>(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); }
} apartment;

struct Folder {
    std::filesystem::path path = dataDir() / L"буфер";
    Folder() { std::filesystem::remove_all(path); }
    ~Folder() { std::filesystem::remove_all(path); }
};

Content textOf(std::string text) {
    Content content;
    content.text = std::move(text);
    return content;
}

std::size_t blobs(const std::filesystem::path& folder) {
    return static_cast<std::size_t>(std::ranges::count_if(std::filesystem::directory_iterator(folder), [](const auto& entry) {
        return entry.path().extension() == L".bin" && entry.path().filename() != L"index.bin";
    }));
}

class Station {
public:
    Station() : turn_(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Platform.Tests")) {
        WaitForSingleObject(turn_.get(), 100000);
        original_ = GetProcessWindowStation();
        desktopBefore_ = GetThreadDesktop(GetCurrentThreadId());
        station_ = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
        MT_CHECK(station_ && SetProcessWindowStation(station_));
        desktop_ = CreateDesktopW(L"MultiToolClipTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        MT_CHECK(desktop_ && SetThreadDesktop(desktop_));
        window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        MT_CHECK(window);
    }
    ~Station() {
        DestroyWindow(window);
        SetThreadDesktop(desktopBefore_);
        SetProcessWindowStation(original_);
        CloseDesktop(desktop_);
        CloseWindowStation(station_);
        ReleaseMutex(turn_.get());
    }
    HWND window = nullptr;

private:
    WinHandle turn_;
    HWINSTA original_ = nullptr, station_ = nullptr;
    HDESK desktopBefore_ = nullptr, desktop_ = nullptr;
};

void isolated(const std::function<void(HWND)>& work) {
    std::exception_ptr failure;
    std::thread([&] {
        static_cast<void>(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        try {
            const Station station;
            work(station.window);
        } catch (...) { failure = std::current_exception(); }
        CoUninitialize();
    }).join();
    if (failure) std::rethrow_exception(failure);
}

}

MT_TEST(items_survive_reopening_and_are_encrypted) {
    const Folder folder;
    Content rich = textOf("Секретный текст");
    rich.html = "<b>Секретный</b>";
    rich.rtf = "{\\rtf1}";
    {
        Store store(folder.path);
        MT_CHECK(store.ready());
        MT_CHECK(store.add(rich, "notepad.exe", {}));
    }
    Store store(folder.path);
    MT_CHECK(store.items().size() == 1 && store.items()[0].rich);
    MT_CHECK(store.content(store.items()[0].id) == rich);
    for (const auto& entry : std::filesystem::directory_iterator(folder.path)) {
        const auto data = readFile(entry.path()).value_or("");
        MT_CHECK(data.find("Секретный") == data.npos && data.find("notepad") == data.npos);
    }
}

MT_TEST(repeated_copy_moves_up_and_keeps_the_pin) {
    const Folder folder;
    Store store(folder.path);
    MT_CHECK(store.add(textOf("one"), "a.exe", {}, {}, 1000000));
    MT_CHECK(store.add(textOf("two"), "a.exe", {}, {}, 1000001));
    const auto id = store.items()[1].id;
    MT_CHECK(store.pin(id, true));
    MT_CHECK(store.add(textOf("one"), "", {}, {}, 1000002));
    MT_CHECK(store.items().size() == 2 && store.items()[0].id == id && store.items()[0].pinned && store.items()[0].source == "a.exe");
    MT_EQ(blobs(folder.path), 2u);
}

MT_TEST(plain_copy_does_not_strip_a_formatted_item) {
    const Folder folder;
    Store store(folder.path);
    auto rich = textOf("one");
    rich.rtf = "{\\rtf1 one}";
    MT_CHECK(store.add(rich, "WINWORD.EXE", {}));
    MT_CHECK(store.add(textOf("one"), "notepad.exe", {}));
    MT_CHECK(store.items().size() == 1 && store.items()[0].source == "WINWORD.EXE" && store.content(store.items()[0].id) == rich);
}

MT_TEST(interrupted_files_are_swept) {
    const Folder folder;
    Store store(folder.path);
    MT_CHECK(store.add(textOf("one"), "a.exe", {}));
    MT_CHECK(writeFileAtomic(folder.path / L"x.bin.tmp-1-1", "left"));
    MT_CHECK(store.prune({}) && !std::filesystem::exists(folder.path / L"x.bin.tmp-1-1") && store.content(store.items()[0].id));
}

MT_TEST(limits_remove_old_items_and_their_files) {
    const Folder folder;
    Store store(folder.path);
    const Limits limits{3, 30, 200};
    MT_CHECK(store.add(textOf("pinned"), "a.exe", limits, {}, 1000));
    MT_CHECK(store.items().size() == 1);
    MT_CHECK(store.pin(store.items()[0].id, true));
    for (int i = 0; i < 6; ++i) MT_CHECK(store.add(textOf("item " + std::to_string(i)), "a.exe", limits, {}, 5000000 + i));
    MT_CHECK(store.items().size() == 4 && store.items().back().pinned);
    MT_EQ(blobs(folder.path), 4u);
    MT_CHECK(store.prune(limits, 5000000 + 31 * 86400));
    MT_CHECK(store.items().size() == 1 && blobs(folder.path) == 1);
    MT_CHECK(!store.add(textOf(std::string(2 * 1024 * 1024, 'x')), "a.exe", {300, 30, 1}));
}

MT_TEST(clearing_and_removing_delete_files) {
    const Folder folder;
    Store store(folder.path);
    for (const auto* text : {"a", "b", "c"}) MT_CHECK(store.add(textOf(text), "a.exe", {}));
    MT_CHECK(store.pin(store.items()[0].id, true));
    MT_CHECK(store.remove({store.items()[2].id}));
    MT_EQ(blobs(folder.path), 2u);
    MT_CHECK(store.clear());
    MT_CHECK(store.items().size() == 1 && blobs(folder.path) == 1);
    MT_CHECK(store.clear(true) && store.items().empty() && blobs(folder.path) == 0);
}

MT_TEST(a_damaged_index_is_not_overwritten_by_a_copy_but_can_be_cleared) {
    const Folder folder;
    {
        Store store(folder.path);
        MT_CHECK(store.add(textOf("a"), "a.exe", {}));
    }
    MT_CHECK(writeFileAtomic(folder.path / L"index.bin", "broken"));
    Store store(folder.path);
    MT_CHECK(!store.ready() && !store.add(textOf("b"), "a.exe", {}));
    MT_CHECK(store.clear(true) && store.reload() && blobs(folder.path) == 0);
}

MT_TEST(queue_returns_items_in_order) {
    const Folder folder;
    Store store(folder.path);
    for (const auto* text : {"a", "b", "c"}) MT_CHECK(store.add(textOf(text), "a.exe", {}));
    const auto first = store.items()[1].id, second = store.items()[0].id;
    MT_CHECK(store.queue({first, "nothing", second}));
    std::size_t left = 9;
    Store other(folder.path);
    MT_CHECK(other.nextQueued() == first && other.dropQueued(first, &left) && left == 1);
    MT_CHECK(store.queue({first}));
    MT_CHECK(store.nextQueued() == second && store.dropQueued(second, &left) && left == 1);
    MT_CHECK(store.queue({second}, unixNow() + 7200));
    MT_CHECK(store.nextQueued() == second && store.dropQueued(second, &left) && left == 0 && !store.nextQueued());
}

MT_TEST(search_ignores_case_and_respects_the_filter) {
    Item item;
    item.kind = "text";
    item.preview = "Привет, МИР";
    item.source = "WINWORD.EXE";
    MT_CHECK(matches(item, "all", L"мир") && matches(item, "text", L"winword") && matches(item, "", L""));
    MT_CHECK(!matches(item, "image", L"") && !matches(item, "pinned", L"") && !matches(item, "all", L"пока"));
}

MT_TEST(clipboard_formats_round_trip_in_a_private_window_station) {
    isolated([](HWND window) {
    Rules rules;
    Content rich = textOf("Текст\r\nвторая строка");
    rich.html = "Version:0.9\r\n<b>Текст</b>";
    rich.rtf = "{\\rtf1 x}";
    MT_CHECK(put(window, rich, false, false));
    MT_CHECK(take(window, rules).state == Taken::State::Own);
    MT_CHECK(put(window, rich, false, false, false));
    auto taken = take(window, rules);
    MT_CHECK(taken.state == Taken::State::Ok && taken.content == rich);
    MT_CHECK(put(window, rich, true, false, false));
    MT_CHECK(take(window, rules).content == textOf(rich.text));

    Content files;
    files.files = {"C:\\Папка\\один.txt", "D:\\два.txt"};
    MT_CHECK(put(window, files, false, false, false));
    MT_CHECK(take(window, rules).content == files);
    rules.files = false;
    MT_CHECK(take(window, rules).state == Taken::State::Empty);

    screen::Image picture(300, 200, 0xFF336699);
    picture.at(5, 6) = 0xFFFF0000;
    MT_CHECK(screen::copyToClipboard(window, picture));
    taken = take(window, rules);
    MT_CHECK(taken.state == Taken::State::Ok && taken.content.kind() == "image" && !taken.thumbnail.empty());
    MT_CHECK(put(window, taken.content, false, false, false));
    const auto again = take(window, rules);
    const auto* first = reinterpret_cast<const std::byte*>(again.content.image.data());
    MT_CHECK(screen::decode({first, first + again.content.image.size()})->pixels == picture.pixels);
    rules.images = false;
    MT_CHECK(take(window, rules).state == Taken::State::Empty);
    });
}

MT_TEST(private_and_excluded_copies_are_never_read) {
    isolated([](HWND window) {
    Rules rules;
    MT_CHECK(put(window, textOf("password"), false, true, false));
    auto taken = take(window, rules);
    MT_CHECK(taken.state == Taken::State::Private && taken.content.empty());
    for (const auto* name : {L"Clipboard Viewer Ignore", L"ExcludeClipboardContentFromMonitorProcessing"}) {
        MT_CHECK(put(window, textOf("password"), false, false, false));
        MT_CHECK(OpenClipboard(window));
        SetClipboardData(RegisterClipboardFormatW(name), GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 4));
        CloseClipboard();
        MT_CHECK(take(window, rules).state == Taken::State::Private);
    }
    MT_CHECK(put(window, textOf("password"), false, false, false));
    MT_CHECK(take(window, rules, {L"", L"", GetClipboardSequenceNumber() + 1}).state == Taken::State::Changed);
    rules.exclude = {L"Vault.exe"};
    for (const Origin& origin : {Origin{L"vault.exe", L"", GetClipboardSequenceNumber()}, Origin{L"", L"VAULT.EXE", GetClipboardSequenceNumber()}})
        MT_CHECK(take(window, rules, origin).state == Taken::State::Excluded);
    MT_CHECK(take(window, rules, {L"notepad.exe", L"notepad.exe", GetClipboardSequenceNumber()}).state == Taken::State::Ok);
    rules.exclude = {L"MT_TEST_CLIP.EXE"};
    taken = take(window, rules);
    MT_CHECK(taken.state == Taken::State::Excluded && taken.content.empty());
    });
}

MT_TEST(limits_are_clamped) {
    const auto limits = limitsFrom(Json::Object{{"clipboard", Json::Object{{"items", 5}, {"days", 9999}}}});
    MT_CHECK(limits.items == 20 && limits.days == 365 && limits.megabytes == 200);
}
