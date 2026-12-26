#include "codes.h"

#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numeric>

namespace mt::screen {
namespace {

constexpr std::array<std::array<std::uint8_t, 40>, 4> correction{{
    {7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
}};
constexpr std::array<std::array<std::uint8_t, 40>, 4> blockCount{{
    {1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    {1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81},
}};

struct Field {
    std::array<std::uint8_t, 512> power{};
    std::array<int, 256> log{};
    Field() {
        int value = 1;
        for (int i = 0; i < 255; ++i) {
            power[i] = power[i + 255] = static_cast<std::uint8_t>(value);
            log[value] = i;
            value <<= 1;
            if (value & 256) value ^= 0x11D;
        }
    }
    std::uint8_t multiply(std::uint8_t a, std::uint8_t b) const { return a && b ? power[log[a] + log[b]] : 0; }
    std::uint8_t inverse(std::uint8_t a) const { return power[255 - log[a]]; }
};

const Field& field() {
    static const Field value;
    return value;
}

bool repair(std::vector<std::uint8_t>& block, int extra) {
    const auto& f = field();
    const int size = static_cast<int>(block.size());
    std::vector<std::uint8_t> syndromes(extra);
    bool clean = true;
    for (int i = 0; i < extra; ++i) {
        std::uint8_t value = 0;
        for (const auto byte : block) value = static_cast<std::uint8_t>(f.multiply(value, f.power[i]) ^ byte);
        syndromes[i] = value;
        clean = clean && !value;
    }
    if (clean) return true;
    std::vector<std::uint8_t> locator{1}, previous{1};
    int errors = 0, gap = 1;
    std::uint8_t scale = 1;
    for (int n = 0; n < extra; ++n) {
        std::uint8_t delta = syndromes[n];
        for (int i = 1; i <= errors && i < static_cast<int>(locator.size()); ++i) delta ^= f.multiply(locator[i], syndromes[n - i]);
        if (!delta) {
            ++gap;
            continue;
        }
        const auto saved = locator;
        const auto factor = f.multiply(delta, f.inverse(scale));
        if (locator.size() < previous.size() + gap) locator.resize(previous.size() + gap);
        for (std::size_t i = 0; i < previous.size(); ++i) locator[i + gap] ^= f.multiply(factor, previous[i]);
        if (2 * errors <= n) {
            errors = n + 1 - errors;
            previous = saved;
            scale = delta;
            gap = 1;
        } else ++gap;
    }
    if (errors * 2 > extra) return false;
    std::vector<std::uint8_t> evaluator(extra);
    for (int i = 0; i < extra; ++i)
        for (int j = 0; j <= i && j < static_cast<int>(locator.size()); ++j) evaluator[i] ^= f.multiply(locator[j], syndromes[i - j]);
    int found = 0;
    for (int position = 0; position < size; ++position) {
        const int exponent = (255 - (size - 1 - position) % 255) % 255;
        const auto at = [&](const std::vector<std::uint8_t>& polynomial, int step) {
            std::uint8_t value = 0;
            for (std::size_t i = 0; i < polynomial.size(); ++i) {
                if (step == 2 && !(i & 1)) continue;
                const auto power = static_cast<int>((step == 2 ? i - 1 : i) * exponent % 255);
                value ^= f.multiply(polynomial[i], f.power[power]);
            }
            return value;
        };
        if (at(locator, 1)) continue;
        const auto slope = at(locator, 2);
        if (!slope) return false;
        const auto root = f.power[(size - 1 - position) % 255];
        block[position] ^= f.multiply(root, f.multiply(at(evaluator, 1), f.inverse(slope)));
        ++found;
    }
    if (found != errors) return false;
    for (int i = 0; i < extra; ++i) {
        std::uint8_t value = 0;
        for (const auto byte : block) value = static_cast<std::uint8_t>(f.multiply(value, f.power[i]) ^ byte);
        if (value) return false;
    }
    return true;
}

int rawModules(int version) {
    int result = (16 * version + 128) * version + 64;
    if (version >= 2) {
        const int marks = version / 7 + 2;
        result -= (25 * marks - 10) * marks - 55;
        if (version >= 7) result -= 36;
    }
    return result;
}

std::vector<int> marks(int version) {
    if (version == 1) return {};
    const int count = version / 7 + 2;
    const int step = version == 32 ? 26 : (version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
    std::vector<int> result(count);
    int place = version * 4 + 10;
    for (int i = count - 1; i > 0; --i, place -= step) result[i] = place;
    result[0] = 6;
    return result;
}

Bits reserved(int version) {
    const int size = version * 4 + 17;
    Bits bits{size, size, std::vector<std::uint8_t>(static_cast<std::size_t>(size) * size)};
    const auto fill = [&](int left, int top, int width, int height) {
        for (int y = top; y < top + height; ++y) for (int x = left; x < left + width; ++x) bits.dark[static_cast<std::size_t>(y) * size + x] = 1;
    };
    fill(0, 0, 9, 9);
    fill(size - 8, 0, 8, 9);
    fill(0, size - 8, 9, 8);
    fill(6, 0, 1, size);
    fill(0, 6, size, 1);
    const auto places = marks(version);
    for (const int x : places) for (const int y : places) {
        const int last = places.back();
        if ((x == 6 && (y == 6 || y == last)) || (x == last && y == 6)) continue;
        fill(x - 2, y - 2, 5, 5);
    }
    if (version >= 7) {
        fill(size - 11, 0, 3, 6);
        fill(0, size - 11, 6, 3);
    }
    return bits;
}

int formatCode(int data) {
    int rest = data;
    for (int i = 0; i < 10; ++i) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
    return (data << 10 | rest) ^ 0x5412;
}

std::optional<int> readFormat(const Bits& grid) {
    const int size = grid.width;
    std::array<int, 2> values{};
    const auto push = [](int& value, bool bit) { value = value << 1 | int(bit); };
    for (int i = 0; i <= 5; ++i) push(values[0], grid.at(i, 8));
    push(values[0], grid.at(7, 8));
    push(values[0], grid.at(8, 8));
    push(values[0], grid.at(8, 7));
    for (int i = 5; i >= 0; --i) push(values[0], grid.at(8, i));
    for (int i = 0; i < 7; ++i) push(values[1], grid.at(8, size - 1 - i));
    for (int i = 0; i < 8; ++i) push(values[1], grid.at(size - 8 + i, 8));
    int best = 4, answer = -1;
    for (int data = 0; data < 32; ++data) {
        for (const int value : values) {
            const int distance = std::popcount(static_cast<unsigned>(value ^ formatCode(data)));
            if (distance < best) {
                best = distance;
                answer = data;
            }
        }
    }
    return answer < 0 ? std::nullopt : std::optional(answer);
}

bool masked(int mask, int x, int y) {
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

class BitReader {
public:
    explicit BitReader(const std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}
    std::size_t left() const { return bytes_.size() * 8 - place_; }
    int take(int count) {
        int value = 0;
        for (; count; --count, ++place_) value = value << 1 | (place_ / 8 < bytes_.size() ? bytes_[place_ / 8] >> (7 - place_ % 8) & 1 : 0);
        return value;
    }

private:
    const std::vector<std::uint8_t>& bytes_;
    std::size_t place_ = 0;
};

std::string fromCodePage(const std::string& bytes, UINT page) {
    const int length = MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    std::wstring wide(length, L'\0');
    MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), length);
    return wideToUtf8(wide).value_or("");
}

std::string readable(const std::string& bytes, int assignment) {
    if (assignment == 20) return fromCodePage(bytes, 932);
    if (assignment == 7) return fromCodePage(bytes, 28595);
    if (assignment == 22) return fromCodePage(bytes, 1251);
    if (utf8ToWide(bytes)) return bytes;
    const bool cyrillic = std::ranges::count_if(bytes, [](char ch) { return static_cast<unsigned char>(ch) >= 0xC0; }) * 3 >
        static_cast<std::ptrdiff_t>(bytes.size());
    return fromCodePage(bytes, cyrillic ? 1251 : 1252);
}

std::optional<std::string> readMessage(const std::vector<std::uint8_t>& data, int version) {
    BitReader bits(data);
    const int band = version <= 9 ? 0 : version <= 26 ? 1 : 2;
    std::string text, bytes;
    int assignment = 0;
    const auto flush = [&] {
        text += readable(bytes, assignment);
        bytes.clear();
    };
    while (bits.left() >= 4) {
        const int mode = bits.take(4);
        if (!mode) break;
        if (mode == 1) {
            int count = bits.take(std::array{10, 12, 14}[band]);
            if (std::size_t(count) * 10 / 3 > bits.left()) return std::nullopt;
            for (; count > 0; count -= 3) {
                const int digits = std::min(3, count), value = bits.take(digits == 3 ? 10 : digits == 2 ? 7 : 4);
                auto part = std::to_string(value);
                if (static_cast<int>(part.size()) > digits) return std::nullopt;
                bytes += std::string(digits - part.size(), '0') + part;
            }
        } else if (mode == 2) {
            constexpr std::string_view letters = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
            int count = bits.take(std::array{9, 11, 13}[band]);
            if (std::size_t(count) * 11 / 2 > bits.left()) return std::nullopt;
            for (; count > 1; count -= 2) {
                const int value = bits.take(11);
                if (value >= 2025) return std::nullopt;
                bytes += letters[value / 45];
                bytes += letters[value % 45];
            }
            if (count) {
                const int value = bits.take(6);
                if (value >= 45) return std::nullopt;
                bytes += letters[value];
            }
        } else if (mode == 4) {
            int count = bits.take(std::array{8, 16, 16}[band]);
            if (std::size_t(count) * 8 > bits.left()) return std::nullopt;
            for (; count; --count) bytes += static_cast<char>(bits.take(8));
        } else if (mode == 8) {
            int count = bits.take(std::array{8, 10, 12}[band]);
            if (std::size_t(count) * 13 > bits.left()) return std::nullopt;
            flush();
            std::string kanji;
            for (; count; --count) {
                const int value = bits.take(13);
                int code = (value / 0xC0) << 8 | value % 0xC0;
                code += code < 0x1F00 ? 0x8140 : 0xC140;
                kanji += static_cast<char>(code >> 8);
                kanji += static_cast<char>(code);
            }
            text += fromCodePage(kanji, 932);
        } else if (mode == 7) {
            flush();
            assignment = bits.take(8);
            if (assignment >= 0xC0) assignment = (assignment & 0x1F) << 16 | bits.take(16);
            else if (assignment >= 0x80) assignment = (assignment & 0x3F) << 8 | bits.take(8);
        } else if (mode == 3) bits.take(16);
        else if (mode == 9) bits.take(8);
        else if (mode != 5) return std::nullopt;
    }
    flush();
    return text;
}

struct Spot { double x = 0, y = 0, module = 0; int hits = 1; };

bool finderRatio(const std::array<int, 5>& runs, double tolerance = 0.6) {
    const int total = std::accumulate(runs.begin(), runs.end(), 0);
    if (total < 7 || std::ranges::find(runs, 0) != runs.end()) return false;
    const double module = total / 7.0, slack = module * tolerance;
    return std::abs(runs[0] - module) < slack && std::abs(runs[1] - module) < slack && std::abs(runs[2] - 3 * module) < 3 * slack &&
        std::abs(runs[3] - module) < slack && std::abs(runs[4] - module) < slack;
}

std::optional<std::pair<double, double>> crossCheck(const Bits& bits, double x, double y, int dx, int dy, int limit) {
    std::array<int, 5> runs{};
    const int cx = static_cast<int>(x), cy = static_cast<int>(y);
    int step = 0;
    if (!bits.at(cx, cy)) return std::nullopt;
    const auto inside = [&](int k) { const int px = cx + k * dx, py = cy + k * dy; return px >= 0 && py >= 0 && px < bits.width && py < bits.height; };
    const auto dark = [&](int k) { return bits.at(cx + k * dx, cy + k * dy); };
    for (; inside(-step) && dark(-step) && runs[2] <= 3 * limit; ++step) ++runs[2];
    for (; inside(-step) && !dark(-step) && runs[1] <= limit; ++step) ++runs[1];
    for (; inside(-step) && dark(-step) && runs[0] <= limit; ++step) ++runs[0];
    int forward = 1;
    for (; inside(forward) && dark(forward) && runs[2] <= 3 * limit; ++forward) ++runs[2];
    const int centreEnd = forward;
    for (; inside(forward) && !dark(forward) && runs[3] <= limit; ++forward) ++runs[3];
    for (; inside(forward) && dark(forward) && runs[4] <= limit; ++forward) ++runs[4];
    if (!finderRatio(runs, 0.75)) return std::nullopt;
    return std::pair{centreEnd - runs[2] / 2.0, std::accumulate(runs.begin(), runs.end(), 0) / 7.0};
}

std::vector<Spot> findSpots(const Bits& bits) {
    std::vector<Spot> spots;
    for (int y = 0; y < bits.height; ++y) {
        std::array<int, 5> runs{};
        int state = 0;
        const auto examine = [&](int end) {
            if (!finderRatio(runs)) return;
            const int total = std::accumulate(runs.begin(), runs.end(), 0);
            const double cx = end - runs[4] - runs[3] - runs[2] / 2.0;
            const auto vertical = crossCheck(bits, cx, y, 0, 1, total);
            if (!vertical) return;
            const double cy = y + vertical->first;
            const auto horizontal = crossCheck(bits, cx, cy, 1, 0, total);
            if (!horizontal) return;
            const double x = std::floor(cx) + horizontal->first, module = (vertical->second + horizontal->second) / 2;
            if (vertical->second > horizontal->second * 1.8 || horizontal->second > vertical->second * 1.8) return;
            for (auto& spot : spots) {
                if (std::abs(spot.x - x) < spot.module * 2 && std::abs(spot.y - cy) < spot.module * 2) {
                    spot.x = (spot.x * spot.hits + x) / (spot.hits + 1);
                    spot.y = (spot.y * spot.hits + cy) / (spot.hits + 1);
                    spot.module = (spot.module * spot.hits + module) / (spot.hits + 1);
                    ++spot.hits;
                    return;
                }
            }
            if (spots.size() < 200) spots.push_back({x, cy, module});
        };
        for (int x = 0; x < bits.width; ++x) {
            if (bits.at(x, y)) {
                if (state & 1) ++state;
                ++runs[state];
            } else if (state & 1) ++runs[state];
            else if (state == 4) {
                examine(x);
                runs = {runs[2], runs[3], runs[4], 1, 0};
                state = 3;
            } else if (state || runs[0]) ++runs[++state];
        }
        if (state == 4) examine(bits.width);
    }
    std::ranges::sort(spots, [](const Spot& a, const Spot& b) { return a.hits * a.module > b.hits * b.module; });
    return spots;
}

struct Homography {
    std::array<double, 8> m{};
    std::pair<double, double> map(double u, double v) const {
        const double w = m[6] * u + m[7] * v + 1;
        return {(m[0] * u + m[1] * v + m[2]) / w, (m[3] * u + m[4] * v + m[5]) / w};
    }
};

std::optional<Homography> solve(const std::array<std::pair<double, double>, 4>& from, const std::array<std::pair<double, double>, 4>& to) {
    double a[8][9]{};
    for (int i = 0; i < 4; ++i) {
        const auto [u, v] = from[i];
        const auto [x, y] = to[i];
        const double first[9]{u, v, 1, 0, 0, 0, -u * x, -v * x, x}, second[9]{0, 0, 0, u, v, 1, -u * y, -v * y, y};
        std::copy_n(first, 9, a[i * 2]);
        std::copy_n(second, 9, a[i * 2 + 1]);
    }
    for (int column = 0; column < 8; ++column) {
        int pivot = column;
        for (int row = column + 1; row < 8; ++row) if (std::abs(a[row][column]) > std::abs(a[pivot][column])) pivot = row;
        if (std::abs(a[pivot][column]) < 1e-9) return std::nullopt;
        if (pivot != column) for (int k = 0; k < 9; ++k) std::swap(a[pivot][k], a[column][k]);
        for (int row = 0; row < 8; ++row) {
            if (row == column) continue;
            const double factor = a[row][column] / a[column][column];
            for (int k = column; k < 9; ++k) a[row][k] -= factor * a[column][k];
        }
    }
    Homography result;
    for (int i = 0; i < 8; ++i) result.m[i] = a[i][8] / a[i][i];
    return result;
}

Bits sample(const Bits& bits, const Homography& map, int size) {
    Bits grid{size, size, std::vector<std::uint8_t>(static_cast<std::size_t>(size) * size)};
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        int votes = 0;
        for (const auto [dx, dy] : {std::pair{.5, .5}, {.35, .5}, {.65, .5}, {.5, .35}, {.5, .65}}) {
            const auto [px, py] = map.map(x + dx, y + dy);
            votes += bits.at(static_cast<int>(std::floor(px)), static_cast<int>(std::floor(py)));
        }
        grid.dark[static_cast<std::size_t>(y) * size + x] = votes >= 3;
    }
    return grid;
}

std::optional<std::pair<double, double>> findMark(const Bits& bits, const Homography& map, int size, double module) {
    const double place = size - 6.5;
    const auto [cx, cy] = map.map(place, place);
    const auto [rx, ry] = map.map(place + 1, place);
    const auto [bx, by] = map.map(place, place + 1);
    double best = 20;
    std::optional<std::pair<double, double>> answer;
    const double reach = std::max(4.0, module * 5), stride = std::max(0.5, module / 4);
    for (double oy = -reach; oy <= reach; oy += stride) for (double ox = -reach; ox <= reach; ox += stride) {
        int score = 0;
        for (int j = -2; j <= 2; ++j) for (int i = -2; i <= 2; ++i) {
            const bool expected = std::max(std::abs(i), std::abs(j)) != 1;
            const double px = cx + ox + i * (rx - cx) + j * (bx - cx), py = cy + oy + i * (ry - cy) + j * (by - cy);
            score += bits.at(static_cast<int>(std::floor(px)), static_cast<int>(std::floor(py))) == expected;
        }
        const double value = score - std::hypot(ox, oy) / reach;
        if (value > best) {
            best = value;
            answer = {cx + ox, cy + oy};
        }
    }
    if (!answer) return answer;
    double sx = 0, sy = 0;
    int count = 0;
    for (double oy = -module; oy <= module; oy += stride) for (double ox = -module; ox <= module; ox += stride) {
        int score = 0;
        for (int j = -2; j <= 2; ++j) for (int i = -2; i <= 2; ++i) {
            const bool expected = std::max(std::abs(i), std::abs(j)) != 1;
            const double px = answer->first + ox + i * (rx - cx) + j * (bx - cx), py = answer->second + oy + i * (ry - cy) + j * (by - cy);
            score += bits.at(static_cast<int>(std::floor(px)), static_cast<int>(std::floor(py))) == expected;
        }
        if (score >= 24) {
            sx += answer->first + ox;
            sy += answer->second + oy;
            ++count;
        }
    }
    if (count) answer = {sx / count, sy / count};
    return answer;
}

std::optional<std::string> readCorner(const Bits& bits, Spot corner, Spot right, Spot down) {
    if ((right.x - corner.x) * (down.y - corner.y) - (right.y - corner.y) * (down.x - corner.x) < 0) std::swap(right, down);
    const double module = (corner.module + right.module + down.module) / 3;
    const double across = std::hypot(right.x - corner.x, right.y - corner.y), along = std::hypot(down.x - corner.x, down.y - corner.y);
    const double angle = std::atan2(right.y - corner.y, right.x - corner.x);
    const double stretch = std::max(std::abs(std::cos(angle)), std::abs(std::sin(angle)));
    for (const double unit : {module * stretch, module}) {
        const double estimate = (across + along) / 2 / unit + 7;
        const int guess = static_cast<int>(std::lround((estimate - 17) / 4));
        for (const int version : {guess, guess - 1, guess + 1, guess - 2, guess + 2}) {
            if (version < 1 || version > 40) continue;
            const int size = version * 4 + 17;
            const std::pair<double, double> fourth{right.x + down.x - corner.x, right.y + down.y - corner.y};
            const std::array from{std::pair{3.5, 3.5}, std::pair{size - 3.5, 3.5}, std::pair{3.5, size - 3.5}, std::pair{size - 3.5, size - 3.5}};
            const std::array to{std::pair{corner.x, corner.y}, std::pair{right.x, right.y}, std::pair{down.x, down.y}, fourth};
            const auto flat = solve(from, to);
            if (!flat) continue;
            if (version >= 2) {
                if (const auto mark = findMark(bits, *flat, size, (across + along) / 2 / (size - 7))) {
                    auto source = from;
                    auto target = to;
                    source[3] = {size - 6.5, size - 6.5};
                    target[3] = *mark;
                    if (const auto map = solve(source, target)) if (auto text = decodeQrGrid(sample(bits, *map, size))) return text;
                }
            }
            if (auto text = decodeQrGrid(sample(bits, *flat, size))) return text;
        }
    }
    return std::nullopt;
}

}

std::optional<std::string> decodeQrGrid(const Bits& grid) {
    const int size = grid.width, version = (size - 17) / 4;
    if (size != grid.height || version < 1 || version > 40 || size != version * 4 + 17) return std::nullopt;
    int timing = 0;
    for (int i = 8; i < size - 8; ++i) timing += (grid.at(i, 6) == (i % 2 == 0)) + (grid.at(6, i) == (i % 2 == 0));
    if (timing * 4 < (size - 16) * 2 * 3) return std::nullopt;
    const auto format = readFormat(grid);
    if (!format) return std::nullopt;
    const int level = std::array{1, 0, 3, 2}[*format >> 3], mask = *format & 7;
    const auto fixed = reserved(version);
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(rawModules(version)) / 8);
    std::size_t place = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int step = 0; step < size; ++step) for (int side = 0; side < 2; ++side) {
            const int x = right - side, y = ((right + 1) & 2) == 0 ? size - 1 - step : step;
            if (fixed.at(x, y) || place >= raw.size() * 8) continue;
            if (grid.at(x, y) != masked(mask, x, y)) raw[place / 8] |= static_cast<std::uint8_t>(0x80 >> place % 8);
            ++place;
        }
    }
    const int blocks = blockCount[level][version - 1], extra = correction[level][version - 1], total = static_cast<int>(raw.size());
    const int shortBlocks = blocks - total % blocks, shortData = total / blocks - extra;
    std::vector<std::vector<std::uint8_t>> parts(blocks);
    std::size_t next = 0;
    for (int i = 0; i <= shortData; ++i) for (int b = 0; b < blocks; ++b) if (i < shortData || b >= shortBlocks) parts[b].push_back(raw[next++]);
    for (int i = 0; i < extra; ++i) for (int b = 0; b < blocks; ++b) parts[b].push_back(raw[next++]);
    std::vector<std::uint8_t> data;
    for (auto& part : parts) {
        if (!repair(part, extra)) return std::nullopt;
        data.insert(data.end(), part.begin(), part.end() - extra);
    }
    return readMessage(data, version);
}

std::vector<Code> readQr(const Bits& bits) {
    auto spots = findSpots(bits);
    if (spots.size() > 24) spots.resize(24);
    std::vector<Code> codes;
    std::vector<char> used(spots.size());
    const int count = static_cast<int>(spots.size());
    struct Triple { double cost; int corner, a, b; };
    std::vector<Triple> triples;
    for (int c = 0; c < count; ++c) for (int a = 0; a < count; ++a) for (int b = a + 1; b < count; ++b) {
        if (a == c || b == c) continue;
        const auto &k = spots[c], &p = spots[a], &q = spots[b];
        const double low = std::min({k.module, p.module, q.module}), high = std::max({k.module, p.module, q.module});
        const double first = std::hypot(p.x - k.x, p.y - k.y), second = std::hypot(q.x - k.x, q.y - k.y);
        if (high > low * 1.8 || first < 10 * low || second < 10 * low) continue;
        const double skew = std::abs((p.x - k.x) * (q.x - k.x) + (p.y - k.y) * (q.y - k.y)) / (first * second);
        const double uneven = std::abs(first - second) / std::max(first, second);
        if (skew > 0.4 || uneven > 0.35) continue;
        triples.push_back({skew + uneven + (high / low - 1) * 0.5, c, a, b});
    }
    std::ranges::sort(triples, {}, &Triple::cost);
    if (triples.size() > 60) triples.resize(60);
    for (const auto& [cost, c, a, b] : triples) {
        if (used[c] || used[a] || used[b]) continue;
        if (auto text = readCorner(bits, spots[c], spots[a], spots[b]); text && !text->empty()) {
            used[c] = used[a] = used[b] = 1;
            const Code code{"qr", std::move(*text)};
            if (std::ranges::find(codes, code) == codes.end()) codes.push_back(code);
        }
    }
    return codes;
}

}
