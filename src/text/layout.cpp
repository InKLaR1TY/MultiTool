#include "scan.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt {
namespace {

using namespace text_detail;

constexpr std::wstring_view enKeys = LR"(`qwertyuiop[]asdfghjkl;'zxcvbnm,./~QWERTYUIOP{}ASDFGHJKL:"ZXCVBNM<>?&@#$^)";
constexpr std::wstring_view ruKeys = LR"(ёйцукенгшщзхъфывапролджэячсмитьбю.ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,?"№;:)";
static_assert(enKeys.size() == ruKeys.size());

constexpr std::string_view russianPairs[] = {
    "033524104404244564533210210000200",
    "602533334034435034462012231000032",
    "350000600503534605205010004140000",
    "370200501502403612322000060050001",
    "350012400500504707004000000000000",
    "460312611503314625214000000020001",
    "601424123033446226550011220000000",
    "261005710603035300002000000000000",
    "472524410403244503003000000032001",
    "512532514264334214450112310000014",
    "900101000002301000630000010000000",
    "570100300602403615344001000000000",
    "350000610602202600004000000036044",
    "652000600501223630104000000050003",
    "460012500602005600343001000061002",
    "504645233234544144550110320000000",
    "250000500403401717013000000021000",
    "360110620502023600235010010030003",
    "330300400405432541372000100023006",
    "550400600503003515403000000036000",
    "513335344024434054550120432000040",
    "360000500700300705034100000000000",
    "750400200501424705222000000000000",
    "560300700802000300002000000020000",
    "360000700603005200043000010002000",
    "340000600803303200022000000003000",
    "050000700800001000003000000000000",
    "000000800000300000000000000000037",
    "602511402082330022340030120000000",
    "800000303003015000620001020000022",
    "000201000006624023280200030000000",
    "603002000001111002260000608000010",
    "800413322001123001150012103000030"
};

constexpr std::string_view englishPairs[] = {
    "054543443411443350464333010",
    "304550130401555040556320030",
    "463006000500601500541500030",
    "460305006405400600505400020",
    "740236020601312510442301020",
    "641453220100435130654122210",
    "450005500600500600504500030",
    "760006034500313410531500030",
    "660006100600111600334300030",
    "242534330000537530355030002",
    "360006000400000730040600000",
    "743007111600304200143301030",
    "660236100600500610023300040",
    "563007010600032550020400020",
    "640455350402303400046320010",
    "432330340201446340634534000",
    "560036004400500550535400010",
    "300000000100000000000900000",
    "651346120502232510334320030",
    "730405004402222330056402010",
    "650216104600210520533301040",
    "334434130400546050665000000",
    "360008000700000400300100000",
    "660015005600216600340000000",
    "731415002600000360007210220",
    "821213010300333450342001000",
    "560008002500310400000100035"
};

constexpr std::wstring_view russianWords =
    L"а|в|и|к|о|с|у|я|бы|во|вы|да|до|ее|её|ей|ему|же|за|из|им|их|ко|ли|мы|на|не|ни|но|ну|об|он|от|по|со|та|те|то|ты|уж|эх|"
    L"без|был|вам|вас|ваш|вид|вот|все|всё|где|год|дай|дал|два|две|для|дом|его|еще|ещё|или|имя|как|код|кто|лет|мир|мне|мой|"
    L"муж|над|нам|нас|наш|нет|она|они|оно|ответ|под|при|про|раз|сам|сек|так|там|тебе|тем|тип|тот|три|тут|цена|час|чем|что|"
    L"шаг|эта|эти|это|этот|звук|пока|сразу|хочу|всем|всех|кофе|ищу|сын|также|себя|себе|тебя|пёс|чек|юг|икс|лук|суп|тур|шум|яд|июнь|идёт|меня|хорошо|хороший|был|была|было|если|есть|тоже|день|дела|идут|можно|нужно|надо|привет|жду|где|кафе";
constexpr std::wstring_view englishWords =
    L"a|i|ai|am|an|as|at|be|by|do|go|he|hi|id|if|in|io|ip|is|it|me|my|no|of|oh|ok|on|or|os|pc|pr|so|tv|ui|up|us|vk|we|"
    L"all|and|any|app|are|art|but|buy|can|css|day|did|dll|doc|dvd|end|exe|fix|for|fps|get|gif|git|got|had|has|her|him|his|"
    L"hot|how|hub|its|job|jpg|key|kbps|let|man|mhz|new|not|now|npm|old|one|our|out|own|pdf|php|png|put|ram|run|saw|say|see|set|she|"
    L"sql|ssd|the|too|try|tv|two|txt|url|usa|usb|use|vpn|was|way|web|who|why|win|xls|xml|yes|yet|you|zip|api|apk|btn|cpu|gpu|"
    L"csv|dns|faq|ftp|html|http|https|json|sms|wifi|yaml|help|keys|next|right|their|them|they|this|that|with|either";

double score(std::wstring_view value, bool toRussian) {
    const auto letterIndex = [&](wchar_t ch) -> std::size_t {
        ch = lower(ch);
        if (toRussian) {
            if (ch == L'ё') ch = L'е';
            return ch >= L'а' && ch <= L'я' ? ch - L'а' + 1 : 0;
        }
        return ch >= L'a' && ch <= L'z' ? ch - L'a' + 1 : 0;
    };
    const auto* pairs = toRussian ? russianPairs : englishPairs;
    std::size_t previous = 0;
    int total = 0;
    for (const auto ch : value) {
        const auto current = letterIndex(ch);
        total += pairs[previous][current] - '0';
        previous = current;
    }
    total += pairs[previous][0] - '0';
    return static_cast<double>(total) / static_cast<double>(value.size() + 1);
}

std::wstring_view core(std::wstring_view value) {
    const auto isLetter = [](wchar_t ch) { return latin(ch) || russian(ch); };
    while (!value.empty() && !isLetter(value.front())) value.remove_prefix(1);
    while (!value.empty() && !isLetter(value.back())) value.remove_suffix(1);
    return value;
}

wchar_t key(wchar_t ch, bool toRussian) {
    const auto position = (toRussian ? enKeys : ruKeys).find(ch);
    return position == std::wstring_view::npos ? ch : (toRussian ? ruKeys : enKeys)[position];
}

std::wstring keys(std::wstring_view value, bool toRussian) {
    std::wstring result(value);
    for (auto& ch : result) ch = key(ch, toRussian);
    return result;
}

bool known(std::wstring_view value, bool isRussian) {
    return oneOf(isRussian ? russianWords : englishWords, lowered(value));
}

bool looksWrong(std::wstring_view value, bool toRussian) {
    const auto original = core(value);
    if (known(original, !toRussian)) return false;
    const auto converted = keys(value, toRussian);
    const auto target = core(converted);
    if (known(target, toRussian)) return true;
    const auto start = static_cast<std::size_t>(original.data() - value.data());
    std::size_t typed = 0;
    if (toRussian) {
        while (typed < start && std::wstring_view(L"`[;,.").find(value[start - typed - 1]) != std::wstring_view::npos) ++typed;
        if (start == typed + 1 && value.front() == L'\'' && !value.ends_with(L'\'')) ++typed;
    }
    auto candidate = target;
    if (!toRussian) {
        auto first = static_cast<std::size_t>(target.data() - converted.data());
        auto last = first + target.size();
        while (first && russian(value[first - 1])) --first;
        while (last < value.size() && russian(value[last]) && converted[last] != L'.' && converted[last] != L',') ++last;
        candidate = std::wstring_view(converted).substr(first, last - first);
    }
    return score(candidate, toRussian) > score(value.substr(start - typed, original.size() + typed), !toRussian);
}

bool plausibleEnding(std::wstring_view value) {
    const auto previous = value.size() > 1 ? value[value.size() - 2] : L' ';
    const auto endsWith = [&](std::initializer_list<std::wstring_view> tails) {
        return std::ranges::any_of(tails, [&](auto tail) { return value.ends_with(tail); });
    };
    switch (value.back()) {
    case L'ё': return true;
    case L'х': return std::wstring_view(L"аеёиоуыэюяр").find(previous) != std::wstring_view::npos;
    case L'ж': return std::wstring_view(L"аеёиоуыэюя").find(previous) != std::wstring_view::npos;
    case L'ю': return std::wstring_view(L"аеёиоуыюяьлрнсз").find(previous) != std::wstring_view::npos;
    case L'б': return endsWith({L"ьб", L"жб", L"ерб", L"олб", L"омб", L"сшиб"}) ||
        oneOf(L"чтоб|клуб|куб|дуб|раб|краб|зуб|груб|труб|гриб|погиб|хлеб|слаб|араб|гроб|сугроб|лоб|губ|рыб|шуб|баб|проб|"
              L"озноб|люб|изб|судеб|учеб|штаб|масштаб|способ|особ|микроб|ошиб|сруб|оглоб|моб", value);
    default: return false;
    }
}

struct Piece {
    std::size_t start = 0;
    std::size_t end = 0;
    std::size_t latinCount = 0;
    std::size_t russianCount = 0;
    bool wrong = false;
    bool uncertain = false;
};

class LayoutFixer {
public:
    explicit LayoutFixer(std::wstring_view input) : input_(input), result_(input) {}

    std::wstring run() {
        const auto trimmed = trim(input_);
        const bool single = std::ranges::none_of(trimmed, space);
        if (!single) protect();
        split();
        std::size_t latinCount = 0;
        std::size_t russianCount = 0;
        for (const auto& piece : pieces_) {
            latinCount += piece.latinCount;
            russianCount += piece.russianCount;
        }
        if (single || !latinCount || !russianCount || !convertWrong()) convertAll();
        return std::move(result_);
    }

private:
    static constexpr std::size_t lookahead = 256;

    static bool keyed(wchar_t ch) {
        return latin(ch) || russian(ch) || digit(ch) || enKeys.find(ch) != enKeys.npos || ruKeys.find(ch) != ruKeys.npos;
    }

    void protect() {
        for (const auto& link : findReferences(input_)) {
            auto start = link.start;
            auto end = link.end;
            const auto text = input_.substr(start, end - start);
            if (link.bare && std::ranges::all_of(text, [](wchar_t ch) { return ch < 0x80; }) &&
                score(core(keys(text, true)), true) > score(text.substr(0, text.rfind(L'.')), false)) continue;
            const auto floor = protected_.empty() ? 0 : protected_.back().end;
            while (start > floor && !word(input_[start - 1]) && !space(input_[start - 1])) --start;
            while (end < input_.size() && !word(input_[end]) && !space(input_[end])) ++end;
            protected_.push_back({start, end});
        }
    }

    void split() {
        auto skip = protected_.begin();
        std::size_t start = 0;
        while (start < input_.size()) {
            while (skip != protected_.end() && skip->end <= start) ++skip;
            if (skip != protected_.end() && start >= skip->start) {
                start = skip->end;
                continue;
            }
            if (!keyed(input_[start])) {
                ++start;
                continue;
            }
            const auto limit = skip == protected_.end() ? input_.size() : skip->start;
            Piece piece{start, start};
            bool separate = false;
            while (piece.end < limit && keyed(input_[piece.end])) {
                const auto ch = input_[piece.end];
                if (separate && ((latin(ch) && piece.russianCount) || (russian(ch) && piece.latinCount))) break;
                separate = !latin(ch) && !russian(ch) && !digit(ch);
                piece.latinCount += latin(ch);
                piece.russianCount += russian(ch);
                ++piece.end;
            }
            start = piece.end;
            pieces_.push_back(piece);
        }
    }

    void convertAll() {
        std::optional<bool> toRussian;
        for (const auto& piece : pieces_) {
            const auto first = input_[piece.start];
            const bool letters = piece.latinCount || piece.russianCount;
            if (letters) toRussian = piece.latinCount >= piece.russianCount;
            auto direction = toRussian;
            if (!direction && !digit(first)) {
                const bool english = enKeys.find(first) != enKeys.npos;
                const bool cyrillic = ruKeys.find(first) != ruKeys.npos;
                if (english != cyrillic) direction = english;
            }
            if (!direction || (!letters && digit(first))) continue;
            for (auto index = piece.start; index < piece.end; ++index) convertKey(index, *direction);
        }
    }

    void convertKey(std::size_t index, bool toRussian) {
        const auto ch = input_[index];
        if (digit(ch)) return;
        if (std::wstring_view(L".,:/").find(ch) != std::wstring_view::npos && index && index + 1 < input_.size() &&
            digit(input_[index - 1]) && digit(input_[index + 1])) return;
        result_[index] = key(ch, toRussian);
    }

    bool besideSymbol(const Piece& piece) const {
        const auto symbol = [&](std::size_t index) { return std::wstring_view(L"+#").find(input_[index]) != std::wstring_view::npos; };
        return (piece.start && symbol(piece.start - 1)) || (piece.end < input_.size() && symbol(piece.end)) || symbol(piece.end - 1);
    }

    void judge(Piece& piece, bool shouting) {
        const auto letters = piece.latinCount + piece.russianCount;
        if (!letters || (piece.latinCount && piece.russianCount)) return;
        const auto text = input_.substr(piece.start, piece.end - piece.start);
        const bool toRussian = piece.latinCount != 0;
        const auto value = core(text);
        if (letters == 1) {
            if (std::ranges::any_of(text, digit)) return;
            const auto ch = value.front();
            if (toRussian) {
                const bool pronoun = std::wstring_view(L"dbrjcezf").find(lower(ch)) != std::wstring_view::npos;
                const auto converted = keys(text, true);
                if (core(converted).size() > 1 && known(core(converted), true)) piece.wrong = true;
                else if (pronoun && lower(ch) == ch) piece.wrong = true;
                else piece.uncertain = pronoun && !besideSymbol(piece);
            } else {
                piece.wrong = std::wstring_view(L"фшШёЁ").find(ch) != std::wstring_view::npos && text.size() == 1;
            }
            return;
        }
        if (letters < 3 && std::ranges::any_of(text, digit)) return;
        const bool wrong = looksWrong(text, toRussian);
        const bool abbreviation = !shouting && letters < 5 && std::ranges::none_of(value, lowercase);
        (abbreviation ? piece.uncertain : piece.wrong) = wrong;
    }

    bool convertMixed(const Piece& piece) {
        const bool toRussian = piece.russianCount >= piece.latinCount;
        const auto text = input_.substr(piece.start, piece.end - piece.start);
        if (text.size() < 3) return false;
        std::wstring candidate(text);
        for (auto& ch : candidate) if (toRussian ? latin(ch) : russian(ch)) ch = key(ch, toRussian);
        const auto value = core(candidate);
        if (std::ranges::any_of(value, [&](wchar_t ch) { return toRussian ? !russian(ch) : !latin(ch); }) ||
            (!known(value, toRussian) && score(value, toRussian) < 4)) return false;
        std::ranges::copy(candidate, result_.begin() + static_cast<std::ptrdiff_t>(piece.start));
        return true;
    }

    bool convertWrong() {
        const bool shouting = std::ranges::none_of(input_, [](wchar_t ch) { return (latin(ch) || russian(ch)) && lowercase(ch); });
        for (auto& piece : pieces_) judge(piece, shouting);
        std::vector<Piece*> words;
        for (auto& piece : pieces_) if (piece.latinCount || piece.russianCount) words.push_back(&piece);
        const auto spread = [&](std::size_t index, std::size_t neighbour) {
            auto& piece = *words[index];
            const auto& other = *words[neighbour];
            if (piece.uncertain && other.wrong && (piece.latinCount != 0) == (other.latinCount != 0)) piece.wrong = true;
        };
        for (std::size_t index = 1; index < words.size(); ++index) spread(index, index - 1);
        for (auto index = words.size(); index-- > 1;) spread(index - 1, index);
        bool changed = false;
        for (const auto* piece : words) {
            if (piece->latinCount && piece->russianCount) changed |= convertMixed(*piece);
            else if (piece->wrong) {
                convertPiece(*piece, piece->latinCount != 0);
                changed = true;
            }
        }
        return changed;
    }

    bool clauseEnds(std::size_t index) const {
        const auto limit = std::min(input_.size(), index + lookahead);
        for (++index; index < limit; ++index) {
            const auto ch = input_[index];
            if (ch == L'\r' || ch == L'\n') return true;
            if (letter(ch)) return uppercase(ch);
            if (digit(ch)) return false;
        }
        return true;
    }

    bool closesLater(std::size_t index, wchar_t closing) const {
        return input_.substr(index + 1, lookahead).find(closing) != input_.npos;
    }

    void convertPiece(const Piece& piece, bool toRussian) {
        const auto isLetter = [&](std::size_t index) { return toRussian ? latin(input_[index]) : russian(input_[index]); };
        auto first = piece.start;
        auto last = piece.end;
        while (!isLetter(first)) ++first;
        while (!isLetter(last - 1)) --last;
        for (auto index = first; index < last; ++index) convertKey(index, toRussian);
        const auto word = std::wstring(core(std::wstring_view(result_).substr(first, last - first)));
        for (auto index = first; index-- > piece.start;) if (!convertLeading(index, toRussian, word)) break;
        for (auto index = last; index < piece.end; ++index) convertTrailing(piece, index, toRussian);
    }

    bool convertLeading(std::size_t index, bool toRussian, const std::wstring& word) {
        if (!toRussian) return false;
        const auto ch = input_[index];
        const auto closing = ch == L'[' ? L']' : ch == L'{' ? L'}' : ch == L'<' ? L'>' : ch;
        const bool letters = std::wstring_view(L"`~,.;'").find(ch) != std::wstring_view::npos;
        const bool paired = std::wstring_view(L"[{<\":@`'").find(ch) != std::wstring_view::npos;
        if (ch == L'@') {
            if (!closesLater(index, ch)) return false;
        } else if (paired ? closes(index, closing) && ((ch != L'[' && ch != L'{') || known(word, true) ||
                (!known(key(ch, true) + word, true) && score(key(ch, true) + word, true) <= score(word, true))) : !letters && ch != L'>') {
            return false;
        }
        result_[index] = key(ch, true);
        return true;
    }

    bool closes(std::size_t index, wchar_t closing) const {
        if (closing != input_[index]) return closesLater(index, closing);
        const auto limit = std::min(input_.size(), index + lookahead);
        for (auto position = index + 1; position < limit; ++position) {
            if (input_[position] != closing) continue;
            const bool ends = position + 1 == input_.size() || !(word(input_[position + 1]) || input_[position + 1] == L'[');
            if (ends && !space(input_[position - 1])) return true;
        }
        return false;
    }

    void convertTrailing(const Piece& piece, std::size_t index, bool toRussian) {
        const auto ch = input_[index];
        if (!toRussian) {
            if (ch == L',' && clauseEnds(index)) result_[index] = L'?';
            return;
        }
        if (ch == L'?') {
            if (!clauseEnds(index)) result_[index] = L',';
            return;
        }
        if (std::wstring_view(L"&/$^").find(ch) != std::wstring_view::npos) {
            result_[index] = key(ch, true);
            return;
        }
        if (ch == L'@') {
            const auto start = index - std::min(index, lookahead);
            if (input_.substr(start, index - start).find(L'@') != std::wstring_view::npos) result_[index] = L'"';
            return;
        }
        if (std::wstring_view(L"[;,.`").find(ch) == std::wstring_view::npos || !russian(result_[index - 1])) return;
        if (index + 1 < input_.size() && input_[index + 1] == ch) return;
        const auto before = core(std::wstring_view(result_).substr(piece.start, index - piece.start));
        const auto after = std::wstring(before) + key(ch, true);
        const bool rare = ch == L',' || ch == L'.' || ch == L';';
        if (known(after, true) || (!(rare && known(before, true)) && plausibleEnding(lowered(after)))) result_[index] = key(ch, true);
    }

    std::wstring_view input_;
    std::wstring result_;
    std::vector<Span> protected_;
    std::vector<Piece> pieces_;
};

}

std::string fixLayout(std::string_view text) {
    const auto input = utf8ToWide(text);
    if (!input) return std::string(text);
    return wideToUtf8(LayoutFixer(*input).run()).value_or(std::string(text));
}

}
