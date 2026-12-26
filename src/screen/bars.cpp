#include "codes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>

namespace mt::screen {
namespace {

constexpr std::array<std::array<int, 4>, 10> digits{{{3, 2, 1, 1}, {2, 2, 2, 1}, {2, 1, 2, 2}, {1, 4, 1, 1}, {1, 1, 3, 2},
    {1, 2, 3, 1}, {1, 1, 1, 4}, {1, 3, 1, 2}, {1, 2, 1, 3}, {3, 1, 1, 2}}};
constexpr std::array<int, 10> firstDigit{0, 11, 13, 14, 19, 25, 28, 21, 22, 26};

constexpr std::string_view code128[] = {
    "212222", "222122", "222221", "121223", "121322", "131222", "122213", "122312", "132212", "221213", "221312", "231212", "112232", "122132",
    "122231", "113222", "123122", "123221", "223211", "221132", "221231", "213212", "223112", "312131", "311222", "321122", "321221", "312212",
    "322112", "322211", "212123", "212321", "232121", "111323", "131123", "131321", "112313", "132113", "132311", "211313", "231113", "231311",
    "112133", "112331", "132131", "113123", "113321", "133121", "313121", "211331", "231131", "213113", "213311", "213131", "311123", "311321",
    "331121", "312113", "312311", "332111", "314111", "221411", "431111", "111224", "111422", "121124", "121421", "141122", "141221", "112214",
    "112412", "122114", "122411", "142112", "142211", "241211", "221114", "413111", "241112", "134111", "111242", "121142", "121241", "114212",
    "124112", "124211", "411212", "421112", "421211", "212141", "214121", "412121", "111143", "111341", "131141", "114113", "114311", "411113",
    "411311", "113141", "114131", "311141", "411131", "211412", "211214", "211232"};
constexpr std::string_view code39Letters = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%*";
constexpr std::array<int, 44> code39{0x034, 0x121, 0x061, 0x160, 0x031, 0x130, 0x070, 0x025, 0x124, 0x064, 0x109, 0x049, 0x148, 0x019, 0x118,
    0x058, 0x00D, 0x10C, 0x04C, 0x01C, 0x103, 0x043, 0x142, 0x013, 0x112, 0x052, 0x007, 0x106, 0x046, 0x016, 0x181, 0x0C1, 0x1C0, 0x091, 0x190,
    0x0D0, 0x085, 0x184, 0x0C4, 0x0A8, 0x0A2, 0x08A, 0x02A, 0x094};

using Runs = std::vector<int>;

double distance(const int* runs, const int* pattern, int count, int modules) {
    const double total = std::accumulate(runs, runs + count, 0);
    const double unit = total / modules;
    if (unit < 0.8) return 9;
    double worst = 0, sum = 0;
    for (int i = 0; i < count; ++i) {
        const double miss = std::abs(runs[i] / unit - pattern[i]);
        worst = std::max(worst, miss);
        sum += miss;
    }
    return worst > 0.8 ? 9 : sum / modules;
}

struct Digit { int value = -1; bool even = false; };

Digit readDigit(const int* runs) {
    Digit best;
    double least = 0.2;
    for (int value = 0; value < 10; ++value) {
        auto pattern = digits[value];
        for (const bool even : {false, true}) {
            if (even) std::ranges::reverse(pattern);
            const double miss = distance(runs, pattern.data(), 4, 7);
            if (miss < least) {
                least = miss;
                best = {value, even};
            }
        }
    }
    return best;
}

bool checksum(std::string_view text) {
    int sum = 0;
    for (std::size_t i = 0; i < text.size(); ++i) sum += (text[text.size() - 1 - i] - '0') * (i % 2 ? 3 : 1);
    return sum % 10 == 0;
}

bool even(const int* runs, int count, double unit) {
    return std::all_of(runs, runs + count, [unit](int run) { return std::abs(run - unit) < unit * 0.7; });
}

std::optional<Code> ean(const Runs& runs, std::size_t start) {
    for (const int half : {6, 4}) {
        const std::size_t need = 3 + half * 4 * 2 + 5 + 3;
        if (start + need > runs.size()) continue;
        const int* at = &runs[start];
        const double unit = std::accumulate(at, at + need, 0) / (half * 14 + 11.0);
        if (unit < 0.8 || !even(at, 3, unit) || !even(at + 3 + half * 4, 5, unit) || !even(at + need - 3, 3, unit)) continue;
        if (start > 1 && runs[start - 1] < unit * 4) continue;
        if (start + need < runs.size() && runs[start + need] < unit * 4) continue;
        std::string text;
        int parity = 0;
        bool ok = true;
        for (int i = 0; i < half * 2 && ok; ++i) {
            const auto digit = readDigit(at + 3 + i * 4 + (i >= half ? 5 : 0));
            ok = digit.value >= 0 && (i < half || !digit.even);
            if (i < half) parity = parity << 1 | int(digit.even);
            text += static_cast<char>('0' + digit.value);
        }
        if (!ok) continue;
        if (half == 6) {
            const auto first = std::ranges::find(firstDigit, parity);
            if (first == firstDigit.end()) continue;
            text.insert(text.begin(), static_cast<char>('0' + (first - firstDigit.begin())));
        } else if (parity) continue;
        if (checksum(text)) return Code{half == 6 ? "ean13" : "ean8", text};
    }
    return std::nullopt;
}

int symbol128(const int* runs) {
    int best = -1;
    double least = 0.2;
    for (int value = 0; value < static_cast<int>(std::size(code128)); ++value) {
        std::array<int, 6> pattern{};
        std::ranges::transform(code128[value], pattern.begin(), [](char ch) { return ch - '0'; });
        const double miss = distance(runs, pattern.data(), 6, 11);
        if (miss < least) {
            least = miss;
            best = value;
        }
    }
    return best;
}

std::optional<Code> readCode128(const Runs& runs, std::size_t start) {
    if (start + 6 * 3 + 7 > runs.size()) return std::nullopt;
    const int first = symbol128(&runs[start]);
    if (first < 103 || first > 105) return std::nullopt;
    const double unit = std::accumulate(&runs[start], &runs[start] + 6, 0) / 11.0;
    if (start > 1 && runs[start - 1] < unit * 5) return std::nullopt;
    std::vector<int> values{first};
    std::size_t place = start + 6;
    for (;; place += 6) {
        if (place + 7 > runs.size() || values.size() > 100) return std::nullopt;
        constexpr std::array stop{2, 3, 3, 1, 1, 1, 2};
        if (distance(&runs[place], stop.data(), 7, 13) < 0.2) break;
        const int value = symbol128(&runs[place]);
        if (value < 0 || value >= 103) return std::nullopt;
        values.push_back(value);
    }
    if (values.size() < 3) return std::nullopt;
    int sum = first;
    for (std::size_t i = 1; i + 1 < values.size(); ++i) sum += static_cast<int>(i) * values[i];
    if (sum % 103 != values.back()) return std::nullopt;
    char set = static_cast<char>('A' + first - 103);
    std::string text;
    bool shift = false;
    for (std::size_t i = 1; i + 1 < values.size(); ++i) {
        const int value = values[i];
        char used = set;
        if (shift) used = set == 'A' ? 'B' : 'A';
        shift = false;
        if (used == 'C') {
            if (value < 100) {
                text += static_cast<char>('0' + value / 10);
                text += static_cast<char>('0' + value % 10);
            } else if (value == 100) set = 'B';
            else if (value == 101) set = 'A';
        } else if (value < 96) text += static_cast<char>(used == 'A' && value >= 64 ? value - 64 : value + 32);
        else if (value == 98) shift = true;
        else if (value == 99) set = 'C';
        else if (value == 100 && used == 'A') set = 'B';
        else if (value == 101 && used == 'B') set = 'A';
    }
    return text.empty() ? std::nullopt : std::optional(Code{"code128", text});
}

int symbol39(const int* runs) {
    std::array<int, 9> sorted{};
    std::copy_n(runs, 9, sorted.begin());
    std::ranges::sort(sorted);
    if (sorted[6] < sorted[5] * 1.5 || sorted[5] > sorted[0] * 3 + 1 || sorted[8] > sorted[6] * 2) return -1;
    int value = 0;
    for (int i = 0; i < 9; ++i) value = value << 1 | int(runs[i] > sorted[5]);
    const auto found = std::ranges::find(code39, value);
    return found == code39.end() ? -1 : static_cast<int>(found - code39.begin());
}

std::optional<Code> readCode39(const Runs& runs, std::size_t start) {
    constexpr int star = 43;
    if (start + 29 > runs.size() || symbol39(&runs[start]) != star) return std::nullopt;
    const int width = std::accumulate(&runs[start], &runs[start] + 9, 0);
    if (start > 1 && runs[start - 1] < width / 3) return std::nullopt;
    std::string text;
    for (std::size_t place = start + 10; place + 9 <= runs.size() && text.size() < 100; place += 10) {
        if (runs[place - 1] > width / 3) return std::nullopt;
        const int value = symbol39(&runs[place]);
        if (value < 0) return std::nullopt;
        if (value == star) return text.size() < 2 ? std::nullopt : std::optional(Code{"code39", text});
        text += code39Letters[value];
    }
    return std::nullopt;
}

}

std::vector<Code> readBars(const Bits& bits) {
    std::map<std::pair<std::string, std::string>, int> votes;
    const auto line = [&](int length, const auto& dark) {
        Runs runs;
        bool color = false;
        int run = 0;
        for (int i = 0; i < length; ++i) {
            const bool value = dark(i);
            if (value == color) ++run;
            else {
                runs.push_back(run);
                run = 1;
                color = value;
            }
        }
        runs.push_back(run);
        if (runs.size() < 24) return;
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t start = 1; start < runs.size(); start += 2) {
                for (const auto& code : {ean(runs, start), readCode128(runs, start), readCode39(runs, start)}) if (code) ++votes[{code->kind, code->text}];
            }
            if (runs.size() % 2 == 0) runs.push_back(0);
            std::ranges::reverse(runs);
        }
    };
    const int rows = std::max(1, bits.height / 80), columns = std::max(1, bits.width / 80);
    for (int y = 0; y < bits.height; y += rows) line(bits.width, [&](int x) { return bits.at(x, y); });
    for (int x = 0; x < bits.width; x += columns) line(bits.height, [&](int y) { return bits.at(x, y); });
    std::vector<Code> codes;
    for (const auto& [code, count] : votes) if (count >= 3) codes.push_back({code.first, code.second});
    return codes;
}

}
