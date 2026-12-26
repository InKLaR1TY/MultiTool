#include "scan.h"

#include <algorithm>
#include <array>
#include <limits>

namespace mt::text_detail {
namespace {

using Form = std::array<std::string_view, 3>;

constexpr Form russianScales[] = {
    {}, {"тысяча", "тысячи", "тысяч"}, {"миллион", "миллиона", "миллионов"},
    {"миллиард", "миллиарда", "миллиардов"}, {"триллион", "триллиона", "триллионов"},
    {"квадриллион", "квадриллиона", "квадриллионов"}, {"квинтиллион", "квинтиллиона", "квинтиллионов"}
};
constexpr std::string_view englishScales[] = {
    "", "thousand", "million", "billion", "trillion", "quadrillion", "quintillion"
};

void append(std::string& output, std::string_view word) {
    if (word.empty()) return;
    if (!output.empty()) output += ' ';
    output += word;
}

std::size_t plural(std::uint64_t number) {
    if (number % 100 >= 11 && number % 100 <= 14) return 2;
    if (number % 10 == 1) return 0;
    if (number % 10 >= 2 && number % 10 <= 4) return 1;
    return 2;
}

void russianGroup(std::string& result, std::size_t value, bool feminine) {
    constexpr std::string_view hundreds[] = {
        "", "сто", "двести", "триста", "четыреста", "пятьсот", "шестьсот", "семьсот", "восемьсот", "девятьсот"
    };
    constexpr std::string_view tens[] = {
        "", "", "двадцать", "тридцать", "сорок", "пятьдесят", "шестьдесят", "семьдесят", "восемьдесят", "девяносто"
    };
    constexpr std::string_view low[] = {
        "", "один", "два", "три", "четыре", "пять", "шесть", "семь", "восемь", "девять",
        "десять", "одиннадцать", "двенадцать", "тринадцать", "четырнадцать",
        "пятнадцать", "шестнадцать", "семнадцать", "восемнадцать", "девятнадцать"
    };
    append(result, hundreds[value / 100]);
    value %= 100;
    if (value >= 20) {
        append(result, tens[value / 10]);
        value %= 10;
    }
    if (feminine && value == 1) append(result, "одна");
    else if (feminine && value == 2) append(result, "две");
    else append(result, low[value]);
}

void englishGroup(std::string& result, std::size_t value) {
    constexpr std::string_view low[] = {
        "", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
        "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"
    };
    constexpr std::string_view tens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};
    if (value >= 100) {
        append(result, low[value / 100]);
        append(result, "hundred");
        value %= 100;
    }
    if (value < 20) append(result, low[value]);
    else {
        append(result, tens[value / 10]);
        if (value % 10 != 0) {
            result += '-';
            result += low[value % 10];
        }
    }
}

std::string spell(std::uint64_t magnitude, bool negative, bool english) {
    if (!magnitude) return english ? "zero" : "ноль";
    std::array<std::size_t, std::size(russianScales)> groups{};
    for (auto& group : groups) {
        group = static_cast<std::size_t>(magnitude % 1000);
        magnitude /= 1000;
    }
    std::string result;
    if (negative) result = english ? "minus" : "минус";
    for (auto index = groups.size(); index-- > 0;) {
        const auto value = groups[index];
        if (!value) continue;
        if (english) {
            englishGroup(result, value);
            append(result, englishScales[index]);
        } else {
            russianGroup(result, value, index == 1);
            if (index) append(result, russianScales[index][plural(value)]);
        }
    }
    return result;
}

std::optional<unsigned> trailingCoins(std::wstring_view input) {
    const auto text = lowered(input.substr(0, 40));
    std::wstring_view rest(text);
    std::size_t length = 0;
    while (length < rest.size() && !digit(rest[length]) && !space(rest[length])) ++length;
    if (!oneOf(L"₽|р|р.|руб|руб.|рубль|рубля|рублей|rub|rub.|rur", rest.substr(0, length)) || input.size() > 40) return std::nullopt;
    rest = trim(rest.substr(length));
    if (rest.empty()) return 0;
    unsigned cents = 0;
    length = 0;
    while (length < rest.size() && length < 2 && digit(rest[length])) cents = cents * 10 + static_cast<unsigned>(rest[length++] - L'0');
    if (!length || !oneOf(L"к|к.|коп|коп.|копейка|копейки|копеек", trim(rest.substr(length)))) return std::nullopt;
    return cents;
}

}

ActionResult numberWords(std::wstring_view input, bool money, bool english) {
    input = trim(input);
    const bool negative = input.starts_with(L'-') || input.starts_with(L'−');
    if (negative || input.starts_with(L'+')) input = trim(input.substr(1));
    if (input.empty() || !digit(input.front())) return failure("error.text.number");
    const auto number = scanNumber(input);
    const auto rest = trim(input.substr(number.length));
    if (number.chained) return failure("error.text.number");

    std::uint64_t whole = 0;
    const auto limit = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + negative;
    const auto point = std::min(number.value.find('.'), number.value.size());
    for (const auto ch : std::string_view(number.value).substr(0, point)) {
        const auto place = static_cast<std::uint64_t>(ch - '0');
        if (whole > (limit - place) / 10) return failure("error.text.range");
        whole = whole * 10 + place;
    }

    unsigned cents = 0;
    const auto fraction = std::string_view(number.value).substr(std::min(point + 1, number.value.size()));
    if ((!money && !fraction.empty()) || fraction.size() > 2) return failure("error.text.number");
    if (!fraction.empty()) cents = static_cast<unsigned>(fraction[0] - '0') * 10;
    if (fraction.size() == 2) cents += static_cast<unsigned>(fraction[1] - '0');
    if (!rest.empty()) {
        const auto coins = money ? trailingCoins(rest) : std::nullopt;
        if (!coins || (*coins && !fraction.empty())) return failure("error.text.number");
        cents += *coins;
    }
    auto result = spell(whole, negative, english);
    if (money) {
        if (!whole && negative && cents) result = (english ? "minus " : "минус ") + result;
        constexpr Form rubles = {"рубль", "рубля", "рублей"};
        constexpr Form kopecks = {"копейка", "копейки", "копеек"};
        append(result, english ? (whole == 1 ? "ruble" : "rubles") : rubles[plural(whole)]);
        append(result, (cents < 10 ? "0" : "") + std::to_string(cents));
        append(result, english ? (cents == 1 ? "kopeck" : "kopecks") : kopecks[plural(cents)]);
    }
    return success(std::move(result));
}

}

