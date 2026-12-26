#include "core/triggers.h"
#include "core/watch.h"
#include "test.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <thread>

using namespace mt;
using namespace mt::core;
using namespace std::chrono;

namespace {

struct TestDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        (L"mt-watch-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    TestDirectory() { std::filesystem::create_directory(path); }
    ~TestDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}

MT_TEST(trigger_times_follow_weekdays_and_local_clock_changes) {
    Trigger trigger;
    trigger.days = {1, 7};
    trigger.minute = 9 * 60 + 15;
    const auto sunday = sys_days{year{2026} / March / 29};
    const auto monday = sunday + days(1);
    const auto convert = [&](TriggerDay date, int minute) -> std::optional<std::int64_t> {
        if (date == sunday) return std::nullopt;
        return duration_cast<seconds>((date + minutes(minute) - hours(2)).time_since_epoch()).count();
    };
    const auto next = nextTriggerTime(trigger, sunday, 0, {}, convert);
    MT_CHECK(next && next->day == monday && next->seconds == *convert(monday, trigger.minute));
    const auto moved = nextTriggerTime(trigger, monday, next->seconds - 100, monday, convert);
    MT_CHECK(moved && moved->day == sunday + days(7));
    const auto late = latestTriggerTime(trigger, monday, next->seconds + 900, {}, convert);
    MT_CHECK(late && late->day == monday);
    MT_CHECK(!latestTriggerTime(trigger, monday, next->seconds + 900, monday, convert));
    MT_CHECK(missedTriggerTime(1000, 4600) && !missedTriggerTime(1000, 4601) && !missedTriggerTime(1000, 999));
}

MT_TEST(trigger_batches_settle_and_hold_at_most_200_files) {
    TriggerFiles files;
    for (int i = 0; i < 500; ++i) files.add(std::to_wstring(i) + L".png");
    FileStamp stamp{10, 42};
    bool opened = false;
    const auto probe = [&](const auto&, bool lock) { return FileProbe{stamp, lock && opened}; };
    MT_CHECK(files.ready(1000, probe).empty());
    ++stamp.size;
    MT_CHECK(files.ready(3000, probe).empty());
    MT_CHECK(files.ready(5000, probe).empty());
    opened = true;
    MT_CHECK(files.ready(5500, probe).size() == 200);
    MT_CHECK(files.ready(5500, probe).size() == 200);
    MT_CHECK(files.ready(5500, probe).size() == 100 && !files.pending());
    MT_CHECK(!files.add(L"0.png") && files.add(L"0.png", true));
}

MT_TEST(trigger_waits_longer_for_a_file_that_stays_open) {
    TriggerFiles files;
    files.add(L"log.txt");
    unsigned opened = 0;
    const auto probe = [&](const auto&, bool lock) { opened += lock; return FileProbe{{1, 1}, false}; };
    for (std::uint64_t now = 0; now < 600000; now += 250) MT_CHECK(files.ready(now, probe).empty());
    MT_CHECK(opened > 10 && opened < 40);
    MT_CHECK(files.nextProbe() <= 600000 + 30000);
}

MT_TEST(trigger_output_memory_cancels_settling_and_rate_limit_is_rolling) {
    TriggerFiles files;
    files.add(L"C:\\In\\A-report.png");
    files.ignore(L"c:\\in\\a-report.png");
    files.add(L"C:\\In\\A-report.png");
    MT_CHECK(!files.pending());
    files.remove(L"C:\\In\\A-report.png");
    files.add(L"C:\\In\\A-report.png");
    MT_CHECK(files.pending());
    MT_CHECK(derivedTriggerPath(L"C:\\In\\A.txt", L"C:\\In\\a-report.png"));
    MT_CHECK(!derivedTriggerPath(L"C:\\In\\A.txt", L"C:\\In\\Alphabet.png"));
    MT_CHECK(derivedTriggerPath(L"C:\\In\\photo.jpg", L"C:\\In\\small_photo.jpg") && !derivedTriggerPath(L"C:\\In\\1.jpg", L"C:\\In\\11.jpg"));
    TriggerLimit limit;
    for (std::uint64_t i = 0; i < 100; ++i) MT_CHECK(limit.start(i));
    MT_CHECK(limit.start(600000));
    MT_CHECK(!limit.start(600000) && limit.paused() && !limit.start(1200000));
}

MT_TEST(folder_watch_observes_burst_growth_rename_and_removal) {
    TestDirectory home;
    const auto watched = home.path / L"watched";
    std::atomic<unsigned> signals = 0;
    FolderWatch watcher({{"0", watched, false}}, [&] { ++signals; });
    const auto until = [&](auto predicate) {
        const auto end = steady_clock::now() + seconds(10);
        while (steady_clock::now() < end) {
            for (const auto& event : watcher.take()) if (predicate(event)) return true;
            std::this_thread::sleep_for(milliseconds(15));
        }
        return false;
    };
    MT_CHECK(until([](const FolderEvent& event) { return event.change == FolderChange::Unavailable; }));
    std::filesystem::create_directory(watched);
    std::ofstream(watched / L"existing.txt") << "old";
    watcher.retry();
    MT_CHECK(until([](const FolderEvent& event) { return event.change == FolderChange::Available; }));
    const auto growing = watched / L"growing.txt";
    TriggerFiles files;
    {
        std::ofstream stream(growing);
        stream << "first" << std::flush;
        MT_CHECK(until([&](const FolderEvent& event) { return event.path == growing && event.change == FolderChange::Added; }));
        files.add(growing);
        const auto probe = [&](const auto& path, bool lock) -> std::optional<FileProbe> {
            const auto size = std::filesystem::file_size(path);
            return FileProbe{{size, 0}, lock && std::ifstream(path).good()};
        };
        MT_CHECK(files.ready(0, probe).empty());
        for (std::uint64_t i = 1; i <= 3; ++i) {
            std::this_thread::sleep_for(seconds(1));
            stream << i << std::flush;
            MT_CHECK(files.ready(i * 1000, probe).empty());
        }
        MT_CHECK(files.ready(4999, probe).empty());
    }
    const auto probe = [&](const auto& path, bool lock) { return FileProbe{{std::filesystem::file_size(path), 0}, lock}; };
    MT_CHECK(files.ready(5000, probe).size() == 1);
    const auto renamed = watched / L"renamed.txt";
    std::filesystem::rename(growing, renamed);
    MT_CHECK(until([&](const FolderEvent& event) { return event.path == renamed && event.change == FolderChange::Added; }));
    for (int i = 0; i < 500; ++i) {
        std::ofstream(watched / (L"burst-" + std::to_wstring(i) + L".txt")) << i;
    }
    std::set<std::filesystem::path> burst;
    MT_CHECK(until([&](const FolderEvent& event) {
        if (event.change == FolderChange::Added && event.path.filename().native().starts_with(L"burst-")) burst.insert(event.path);
        return burst.size() == 500;
    }));
    std::filesystem::remove_all(watched);
    watcher.retry();
    MT_CHECK(until([](const FolderEvent& event) { return event.change == FolderChange::Unavailable; }));
    MT_CHECK(signals > 0);
}
