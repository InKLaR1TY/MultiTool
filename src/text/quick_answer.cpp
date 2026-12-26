#include "scan.h"
#include "shared/strings.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mt {
namespace {

using namespace text_detail;

struct Decimal {
    double value = 0;
    std::size_t length = 0;
    bool valid = false;
};

Decimal decimal(std::wstring_view input) {
    const auto number = scanNumber(input);
    auto length = number.length;
    if (number.chained || number.value.empty()) return {0, length, false};
    if (number.value.find('.') == std::string::npos && length < input.size() && (input[length] == L'.' || input[length] == L',')) ++length;
    double value = 0;
    const auto end = number.value.data() + number.value.size();
    const auto parsed = std::from_chars(number.value.data(), end, value);
    return {value, length, parsed.ec == std::errc{} && parsed.ptr == end};
}

struct Value {
    double number = 0;
    bool percent = false;
};

class Calculator {
public:
    explicit Calculator(std::wstring_view input) : remaining_(input) {}

    double run() {
        const auto result = sum().number;
        if (!trim(remaining_).empty()) fail("error.text.expression");
        return result;
    }

    std::string_view error() const { return error_; }

private:
    bool take(std::wstring_view token) {
        remaining_ = trim(remaining_);
        if (!remaining_.starts_with(token)) return false;
        remaining_.remove_prefix(token.size());
        return true;
    }

    void fail(std::string_view key) {
        if (error_.empty()) error_ = key;
    }

    Value checked(double number) {
        if (!std::isfinite(number)) fail("error.text.range");
        return {number};
    }

    Value sum() {
        auto left = product();
        while (error_.empty()) {
            const bool plus = take(L"+");
            if (!plus && !take(L"-") && !take(L"−")) break;
            const auto right = product();
            const auto adjustment = right.percent ? left.number * right.number : right.number;
            const auto total = left.number + (plus ? adjustment : -adjustment);
            const bool noise = std::abs(total) < 1e-15 * std::max(std::abs(left.number), std::abs(adjustment));
            left = checked(noise ? 0 : total);
        }
        return left;
    }

    Value product() {
        auto left = unary();
        while (error_.empty()) {
            if (take(L"*") || take(L"×") || take(L"·") || take(L"x") || take(L"х") || trim(remaining_).starts_with(L'(') || (left.percent && (take(L"от") || take(L"of")))) {
                left = checked(left.number * unary().number);
            } else if (take(L"/") || take(L"÷") || take(L":")) {
                const auto right = unary();
                if (error_.empty() && right.number == 0) fail("error.text.divide_zero");
                if (error_.empty()) left = checked(left.number / right.number);
            } else {
                break;
            }
        }
        return left;
    }

    Value unary() {
        if (take(L"+")) return unary();
        if (take(L"-") || take(L"−")) {
            auto result = unary();
            result.number = -result.number;
            return result;
        }
        auto base = atom();
        if (error_.empty() && take(L"^")) {
            const auto exponent = unary();
            if (error_.empty()) base = checked(std::pow(base.number, exponent.number));
        }
        return base;
    }

    Value atom() {
        Value result;
        if (take(L"(")) {
            result = sum();
            if (!take(L")")) fail("error.text.expression");
        } else {
            const auto parsed = decimal(remaining_);
            if (!parsed.valid) fail(parsed.length > 1 ? "error.text.range" : "error.text.expression");
            remaining_.remove_prefix(parsed.length);
            result.number = parsed.value;
        }
        if (take(L"%")) result = {result.number / 100, true};
        return result;
    }

    std::wstring_view remaining_;
    std::string_view error_;
};

enum class Dimension { Length, Mass, Temperature, Data, Time, Speed };

struct Unit {
    Dimension dimension;
    std::string_view name;
    double scale;
    double offset;
    std::wstring_view aliases;
};

constexpr Unit units[] = {
    {Dimension::Length, "m", 1, 0,
        L"m|meter|meters|metre|metres|м|метр|метра|метры|метров|метрах|метру|метре|метром|метрами"},
    {Dimension::Length, "km", 1000, 0,
        L"km|kilometer|kilometers|kilometre|kilometres|км|километр|километра|километры|километров|километрах|километру|километре|километром|километрами"},
    {Dimension::Length, "cm", .01, 0,
        L"cm|centimeter|centimeters|centimetre|centimetres|см|сантиметр|сантиметра|сантиметры|сантиметров|сантиметрах|сантиметру|сантиметре|сантиметром|сантиметрами"},
    {Dimension::Length, "mm", .001, 0,
        L"mm|millimeter|millimeters|millimetre|millimetres|мм|миллиметр|миллиметра|миллиметры|миллиметров|миллиметрах|миллиметру|миллиметре|миллиметром|миллиметрами"},
    {Dimension::Length, "mi", 1609.344, 0,
        L"mi|mile|miles|ми|миля|милю|мили|миль|милях|миле|милям"},
    {Dimension::Length, "yd", .9144, 0,
        L"yd|yds|yard|yards|ярд|ярда|ярды|ярдов|ярдах|ярду|ярде|ярдом|ярдами"},
    {Dimension::Length, "ft", .3048, 0,
        L"ft|foot|feet|'|′|фут|фута|футы|футов|футах|футу|футе|футом|футами"},
    {Dimension::Length, "in", .0254, 0,
        L"in|inch|inches|\"|″|дюйм|дюйма|дюймы|дюймов|дюймах|дюйму|дюйме|дюймом|дюймами"},
    {Dimension::Mass, "kg", 1, 0,
        L"kg|kgs|kilo|kilos|kilogram|kilograms|кг|кило|килограмм|килограмма|килограммы|килограммов|килограммах|килограмму|килограмме|килограммом|килограммами"},
    {Dimension::Mass, "g", .001, 0,
        L"g|gr|gram|grams|г|гр|грамм|грамма|граммы|граммов|граммах|грамму|грамме|граммом|граммами"},
    {Dimension::Mass, "mg", .000001, 0,
        L"mg|milligram|milligrams|мг|миллиграмм|миллиграмма|миллиграммы|миллиграммов|миллиграммах|миллиграмму|миллиграмме|миллиграммом|миллиграммами"},
    {Dimension::Mass, "t", 1000, 0,
        L"t|ton|tons|tonne|tonnes|т|тонна|тонну|тонны|тонн|тоннах|тонне"},
    {Dimension::Mass, "lb", .45359237, 0,
        L"lb|lbs|pound|pounds|фунт|фунта|фунты|фунтов|фунтах|фунту|фунте|фунтом|фунтами"},
    {Dimension::Mass, "oz", .028349523125, 0,
        L"oz|ounce|ounces|унция|унцию|унции|унций|унциях"},
    {Dimension::Temperature, "c", 1, 273.15,
        L"c|°c|℃|celsius|degrees celsius|degree celsius|degrees c|deg c|°с|цельсий|цельсия|цельсии|цельсиях|градус|градуса|градусов|градусы|градусах|градус цельсия|градуса цельсия|градусов цельсия|градусы цельсия|градусах цельсия|градус с|градуса с|градусов с|°"},
    {Dimension::Temperature, "f", 5.0 / 9, 273.15 - 32 * (5.0 / 9),
        L"f|°f|℉|fahrenheit|degrees fahrenheit|degree fahrenheit|degrees f|deg f|ф|°ф|фаренгейт|фаренгейта|фаренгейты|фаренгейтах|фаренгейте|градус фаренгейта|градуса фаренгейта|градусов фаренгейта|градусы фаренгейта|градусах фаренгейта"},
    {Dimension::Temperature, "k", 1, 0,
        L"k|°k|kelvin|kelvins|к|°к|кельвин|кельвина|кельвины|кельвинов|кельвинах"},
    {Dimension::Data, "bit", .125, 0,
        L"bit|bits|бит|бита|биты|битов|битах|биту|бите|битом|битами"},
    {Dimension::Data, "kbit", 125, 0,
        L"kbit|kbits|kilobit|kilobits|кбит|килобит|килобита|килобиты|килобитов|килобитах|килобиту|килобите|килобитом|килобитами"},
    {Dimension::Data, "mbit", 125000, 0,
        L"mbit|mbits|megabit|megabits|мбит|мегабит|мегабита|мегабиты|мегабитов|мегабитах|мегабиту|мегабите|мегабитом|мегабитами"},
    {Dimension::Data, "gbit", 125000000, 0,
        L"gbit|gbits|gigabit|gigabits|гбит|гигабит|гигабита|гигабиты|гигабитов|гигабитах|гигабиту|гигабите|гигабитом|гигабитами"},
    {Dimension::Data, "b", 1, 0,
        L"b|byte|bytes|б|байт|байта|байты|байтов|байтах|байту|байте|байтом|байтами"},
    {Dimension::Data, "kb", 1000, 0,
        L"kb|kbyte|kbytes|kilobyte|kilobytes|кб|кбайт|килобайт|килобайта|килобайты|килобайтов|килобайтах|килобайту|килобайте|килобайтом|килобайтами"},
    {Dimension::Data, "mb", 1e6, 0,
        L"mb|mbyte|mbytes|megabyte|megabytes|мб|мбайт|мегабайт|мегабайта|мегабайты|мегабайтов|мегабайтах|мегабайту|мегабайте|мегабайтом|мегабайтами"},
    {Dimension::Data, "gb", 1e9, 0,
        L"gb|gbyte|gbytes|gigabyte|gigabytes|гб|гбайт|гигабайт|гигабайта|гигабайты|гигабайтов|гигабайтах|гигабайту|гигабайте|гигабайтом|гигабайтами"},
    {Dimension::Data, "tb", 1e12, 0,
        L"tb|tbyte|tbytes|terabyte|terabytes|тб|тбайт|терабайт|терабайта|терабайты|терабайтов|терабайтах|терабайту|терабайте|терабайтом|терабайтами"},
    {Dimension::Data, "kib", 1024, 0,
        L"kib|kibibyte|kibibytes|киб|кибибайт|кибибайта|кибибайты|кибибайтов|кибибайтах|кибибайту|кибибайте|кибибайтом|кибибайтами"},
    {Dimension::Data, "mib", 1048576, 0,
        L"mib|mebibyte|mebibytes|миб|мебибайт|мебибайта|мебибайты|мебибайтов|мебибайтах|мебибайту|мебибайте|мебибайтом|мебибайтами"},
    {Dimension::Data, "gib", 1073741824, 0,
        L"gib|gibibyte|gibibytes|гиб|гибибайт|гибибайта|гибибайты|гибибайтов|гибибайтах|гибибайту|гибибайте|гибибайтом|гибибайтами"},
    {Dimension::Time, "ms", .001, 0,
        L"ms|msec|millisecond|milliseconds|мс|миллисекунда|миллисекунды|миллисекунд|миллисекундах|миллисекунду|миллисекунде|миллисекундой"},
    {Dimension::Time, "s", 1, 0,
        L"s|sec|secs|second|seconds|с|сек|секунда|секунды|секунд|секундах|секунду|секунде|секундой"},
    {Dimension::Time, "min", 60, 0,
        L"min|mins|minute|minutes|мин|минута|минуты|минут|минутах|минуту|минуте|минутой"},
    {Dimension::Time, "h", 3600, 0,
        L"h|hr|hrs|hour|hours|ч|час|часа|часы|часов|часах|часе"},
    {Dimension::Time, "d", 86400, 0,
        L"d|day|days|д|дн|день|дня|дни|дней|днях|сутки|суток|сутках"},
    {Dimension::Time, "week", 604800, 0,
        L"w|wk|wks|week|weeks|нед|неделя|неделю|недели|недель|неделях|неделе"},
    {Dimension::Time, "year", 31536000, 0,
        L"y|yr|yrs|year|years|год|года|годы|годов|годах|году|лет"},
    {Dimension::Speed, "mps", 1, 0,
        L"m/s|mps|meters per second|metres per second|meter per second|м/с|м/сек|метр в секунду|метра в секунду|метры в секунду|метров в секунду|метрах в секунду"},
    {Dimension::Speed, "kph", 1.0 / 3.6, 0,
        L"km/h|kph|kmh|km/hr|kilometers per hour|kilometres per hour|kilometer per hour|км/ч|км/час|км в час|километр в час|километра в час|километры в час|километров в час|километрах в час"},
    {Dimension::Speed, "mph", .44704, 0,
        L"mph|mi/h|miles per hour|mile per hour|миль/ч|миль/час|мили/ч|миля в час|милю в час|мили в час|миль в час|милях в час"},
    {Dimension::Speed, "knot", .514444444444444444, 0,
        L"kn|kt|kts|knot|knots|уз|узел|узла|узлы|узлов|узлах"}
};

const Unit* unitFor(std::wstring_view alias) {
    for (const auto& unit : units) {
        auto names = unit.aliases;
        while (!names.empty()) {
            const auto bar = names.find(L'|');
            if (names.substr(0, bar) == alias) return &unit;
            if (bar == names.npos) break;
            names.remove_prefix(bar + 1);
        }
    }
    return nullptr;
}

std::string formatted(double value, bool unit) {
    if (value == 0) return "0";
    const auto magnitude = std::abs(value);
    char buffer[400];
    std::to_chars_result converted{};
    if (magnitude <= 9007199254740992.0 && value == std::trunc(value)) {
        converted = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, 0);
    } else if (magnitude >= 1e-9 && magnitude < 1e15) {
        const auto exponent = static_cast<int>(std::floor(std::log10(magnitude)));
        const int digits = unit ? std::max(4, 3 - exponent) : std::max(2, 11 - exponent);
        converted = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, digits);
    } else {
        converted = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::general, unit ? 6 : 12);
    }
    std::string result(buffer, converted.ptr);
    if (result.find('.') != result.npos && result.find('e') == result.npos) {
        while (result.ends_with('0')) result.pop_back();
        if (result.ends_with('.')) result.pop_back();
    }
    return result == "-0" ? "0" : result;
}

std::optional<QuickAnswer> convert(std::wstring_view input, QuickAnswer answer) {
    const bool negative = input.starts_with(L'-') || input.starts_with(L'−');
    if (negative || input.starts_with(L'+')) input = trim(input.substr(1));
    const auto parsed = decimal(input);
    if (!parsed.valid) return std::nullopt;
    const auto suffix = trim(input.substr(parsed.length));
    if (unitFor(suffix)) return std::nullopt;
    for (const std::wstring_view separator : {L" в ", L" во ", L" to ", L" in ", L" into "}) {
        auto position = suffix.find(separator);
        while (position != suffix.npos) {
            const auto from = trim(suffix.substr(0, position));
            const auto into = trim(suffix.substr(position + separator.size()));
            const auto* source = unitFor(from);
            const auto* target = unitFor(into);
            if (source && target) {
                const auto* celsius = unitFor(L"°c");
                if (source->dimension != target->dimension) {
                    if (from == L"с" && target->dimension == Dimension::Temperature) source = celsius;
                    if (into == L"с" && source->dimension == Dimension::Temperature) target = celsius;
                }
                if (source->dimension != target->dimension) {
                    answer.errorKey = "error.text.units";
                    return answer;
                }
                const bool temperature = source->dimension == Dimension::Temperature;
                const auto settled = [&](double number) { return temperature && std::abs(number) < 1e-9 ? 0 : number; };
                const double value = negative ? -parsed.value : parsed.value;
                const double base = settled(value * source->scale + source->offset);
                const double result = settled((base - target->offset) / target->scale);
                if (!std::isfinite(result) || (temperature && base < 0)) answer.errorKey = "error.text.range";
                else {
                    answer.value = formatted(result, true);
                    answer.unitKey = "text.unit." + std::string(target->name);
                }
                return answer;
            }
            position = suffix.find(separator, position + 1);
        }
    }
    return std::nullopt;
}

struct NumberGroups {
    std::vector<std::wstring_view> values;
    std::wstring separators;
    bool regular = false;
};

NumberGroups groupsOf(std::wstring_view input) {
    NumberGroups result;
    while (!input.empty() && digit(input.front())) {
        const auto length = static_cast<std::size_t>(std::ranges::find_if_not(input, digit) - input.begin());
        result.values.push_back(input.substr(0, length));
        input.remove_prefix(length);
        if (input.empty()) {
            result.regular = true;
            break;
        }
        result.separators += input.front();
        input.remove_prefix(1);
    }
    return result;
}

int numeric(std::wstring_view digits) {
    int result = 0;
    for (const auto ch : digits.substr(0, 6)) result = result * 10 + (ch - L'0');
    return result;
}

bool dateOrTime(std::wstring_view input) {
    const auto [values, separators, regular] = groupsOf(input);
    if (!regular || values.size() < 2) return false;
    const auto uniform = std::ranges::all_of(separators, [&](wchar_t ch) { return ch == separators.front(); });
    if (!uniform) return false;
    const auto pair = [&](std::size_t index) { return values[index].size() == 2 ? numeric(values[index]) : 99; };
    const auto within = [](int value, int low, int high) { return value >= low && value <= high; };
    if (separators.front() == L':') {
        return values.size() < 4 && values[0].size() < 3 && numeric(values[0]) < 24 && pair(1) < 60 && (values.size() == 2 || pair(2) < 60);
    }
    if (values.size() != 3 || std::wstring_view(L"./-").find(separators.front()) == std::wstring_view::npos) return false;
    const bool yearFirst = values[0].size() == 4 && values[1].size() < 3 && values[2].size() < 3 &&
        within(numeric(values[1]), 1, 12) && within(numeric(values[2]), 1, 31);
    const bool yearLast = values[2].size() == 4 && values[0].size() < 3 && values[1].size() < 3 &&
        within(numeric(values[0]), 1, 31) && within(numeric(values[1]), 1, 31) &&
        (numeric(values[0]) < 13 || numeric(values[1]) < 13);
    return yearFirst || yearLast;
}

bool notExpression(std::wstring_view input) {
    const auto phones = findPhones(input);
    if (!phones.empty() && !phones.front().start && phones.front().end == input.size()) return true;
    const auto blank = std::min(input.find(L' '), input.size());
    if (dateOrTime(input.substr(0, blank)) &&
        (blank == input.size() || dateOrTime(trim(input.substr(blank))))) return true;
    const auto [values, separators, regular] = groupsOf(input);
    if (!regular) return false;
    if (values.size() > 2 && std::ranges::all_of(separators, [](wchar_t ch) { return ch == L'.'; }) && !decimal(input).valid) return true;
    return separators == L"--" && values[0].size() == 3 && values[1].size() == 2 && values[2].size() == 2 &&
        !(values[1].back() == L'0' && values[2].back() == L'0');
}

std::wstring prepared(std::wstring_view input) {
    std::wstring result;
    for (const auto ch : trim(input)) {
        if (space(ch) && !result.empty() && result.back() == L' ') continue;
        result += space(ch) ? L' ' : lower(ch);
    }
    auto text = std::wstring_view(result);
    while (text.ends_with(L'?')) text = trim(text.substr(0, text.size() - 1));
    while (text.ends_with(L'=')) text = trim(text.substr(0, text.size() - 1));
    if (text.starts_with(L'=')) text = trim(text.substr(1));
    return std::wstring(text);
}

}

std::optional<QuickAnswer> quickAnswer(std::string_view query) {
    if (query.size() > 512) return std::nullopt;
    const auto wide = utf8ToWide(query);
    if (!wide) return std::nullopt;
    const auto input = prepared(*wide);
    if (input.empty() || (!digit(input.front()) && std::wstring_view(L"(+-−.,").find(input.front()) == std::wstring_view::npos) ||
        std::ranges::none_of(input, digit)) return std::nullopt;
    QuickAnswer answer{wideToUtf8(trim(*wide)).value_or(""), {}, {}, {}};
    if (auto unitAnswer = convert(input, answer)) return unitAnswer;
    if (notExpression(input)) return std::nullopt;

    auto expression = input;
    for (const std::wstring_view token : {L"от", L"of", L"x", L"х"}) {
        for (auto index = expression.find(token); index != expression.npos; index = expression.find(token, index)) {
            expression.erase(index, token.size());
        }
    }
    if (std::ranges::any_of(expression, [](wchar_t ch) {
        return !digit(ch) && !space(ch) && std::wstring_view(L".,+-−*/:^%()×÷·").find(ch) == std::wstring_view::npos;
    })) return std::nullopt;
    Calculator calculator(input);
    const auto result = calculator.run();
    if (calculator.error().empty()) answer.value = formatted(result, false);
    else answer.errorKey = calculator.error();
    return answer;
}

}
