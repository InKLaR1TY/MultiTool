#include "support.h"

#include "shared/win_handle.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>

namespace mt::formats::test {

namespace {

const bool unbuffered = [] {
    std::cout << std::unitbuf;
    return true;
}();

}

bool same(std::string_view actual, std::string_view expected) {
    if (actual != expected) std::cerr << "actual   {" << actual << "}\nexpected {" << expected << "}\n";
    return actual == expected;
}

TemporaryFolder::TemporaryFolder() {
    static std::atomic<int> counter = 0;
    path_ = std::filesystem::temp_directory_path()
        / (L"mt-formats-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counter));
    std::filesystem::create_directories(path_);
}

TemporaryFolder::~TemporaryFolder() {
    std::error_code error;
    std::filesystem::remove_all(longPath(path_), error);
}

std::filesystem::path fixture(std::wstring_view name) {
    return std::filesystem::path(MT_FORMATS_FIXTURES) / name;
}

Bytes fixtureBytes(std::wstring_view name) {
    return ok(readFileBytes(fixture(name), 1u << 26));
}

std::string fixtureText(std::wstring_view name) {
    return std::string(asText(fixtureBytes(name)));
}

void writeFile(const std::filesystem::path& path, ByteView bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    MT_CHECK(file.good());
}

void mutate(Bytes& bytes, Random& random) {
    const unsigned changes = 1 + random.below(6);
    for (unsigned change = 0; change < changes && !bytes.empty(); ++change) {
        const std::size_t position = random.below(static_cast<std::uint32_t>(bytes.size()));
        const auto place = bytes.begin() + static_cast<std::ptrdiff_t>(position);
        const std::size_t span = std::min<std::size_t>(bytes.size() - position, 1 + random.below(40));
        switch (random.below(6)) {
        case 0: *place ^= static_cast<std::uint8_t>(1u << random.below(8)); break;
        case 1: *place = static_cast<std::uint8_t>(random.next()); break;
        case 2: bytes.erase(place, place + static_cast<std::ptrdiff_t>(span)); break;
        case 3: {
            const Bytes part(place, place + static_cast<std::ptrdiff_t>(span));
            const auto target = bytes.begin() + random.below(static_cast<std::uint32_t>(bytes.size()));
            bytes.insert(target, part.begin(), part.end());
            break;
        }
        case 4: bytes.resize(position); break;
        default: *place = static_cast<std::uint8_t>(random.below(2) ? 0xFF : 0); break;
        }
    }
}

int runProgram(const std::wstring& commandLine, const std::filesystem::path& directory) {
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    std::wstring command = commandLine;
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(),
        &startup, &process)) return -1;
    const WinHandle handle(process.hProcess);
    const WinHandle thread(process.hThread);
    if (WaitForSingleObject(handle.get(), 60000) != WAIT_OBJECT_0) {
        TerminateProcess(handle.get(), 1);
        return -2;
    }
    DWORD code = 0;
    GetExitCodeProcess(handle.get(), &code);
    return static_cast<int>(code);
}

std::filesystem::path systemProgram(std::wstring_view name) {
    wchar_t folder[MAX_PATH];
    GetSystemDirectoryW(folder, MAX_PATH);
    return std::filesystem::path(folder) / name;
}

double measureMegabytesPerSecond(std::uint64_t bytes, const std::function<void()>& work, int rounds) {
    double best = 0;
    for (int round = 0; round < rounds; ++round) {
        const auto start = std::chrono::steady_clock::now();
        work();
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        best = std::max(best, static_cast<double>(bytes) / 1e6 / std::max(elapsed.count(), 1e-9));
    }
    return best;
}

unsigned fuzzRounds(unsigned release) {
#ifdef NDEBUG
    return release;
#else
    return std::max(1u, release / 20);
#endif
}

}
