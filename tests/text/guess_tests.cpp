#include "text/guess.h"
#include "text/layout_words.h"
#include "guess_samples.h"
#include "test.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_set>
#include <utility>

using namespace mt;

namespace {

bool punctuation(wchar_t ch) {
    return std::wstring_view(L".,?!:;").find(ch) != std::wstring_view::npos;
}

std::pair<unsigned, unsigned> falsePositives(std::wstring_view prose, TypingLayout layout) {
    std::wistringstream input{std::wstring(prose)};
    std::wstring word;
    unsigned total = 0, fixes = 0;
    LayoutWord result;
    while (input >> word) {
        while (!word.empty() && punctuation(word.back())) word.pop_back();
        if (word.empty()) continue;
        ++total;
        if (guessLayout(word, layout, result)) ++fixes;
    }
    return {total, fixes};
}

std::pair<unsigned, unsigned> recovery(std::wstring_view words, TypingLayout layout) {
    std::wistringstream input{std::wstring(words)};
    std::wstring word;
    std::unordered_set<std::wstring> seen;
    unsigned total = 0, fixes = 0;
    LayoutWord result;
    const auto wrong = otherLayout(layout);
    while (input >> word) {
        if (word.size() < 4 || !seen.insert(word).second) continue;
        std::wstring typed;
        for (const auto ch : word) typed += layoutLetter(ch, layout);
        ++total;
        if (guessLayout(typed, wrong, result) && result.view() == word) ++fixes;
    }
    return {total, fixes};
}

}

MT_TEST(automatic_layout_leaves_bilingual_prose_alone) {
    const auto [en, wrongEn] = falsePositives(englishSentences, TypingLayout::English);
    const auto [ru, wrongRu] = falsePositives(russianSentences, TypingLayout::Russian);
    std::cout << "autolayout_prose_en=" << wrongEn << '/' << en << " ru=" << wrongRu << '/' << ru << '\n';
    MT_CHECK(en >= 900 && ru >= 900 && en + ru >= 2000);
    MT_CHECK(wrongEn + wrongRu <= 1);
}

MT_TEST(automatic_layout_recovers_frequent_words_both_ways) {
    const auto [en, recoveredEn] = recovery(englishFrequent, TypingLayout::English);
    const auto [ru, recoveredRu] = recovery(russianFrequent, TypingLayout::Russian);
    std::cout << "autolayout_recovery_en=" << recoveredEn << '/' << en << " ru=" << recoveredRu << '/' << ru << '\n';
    MT_CHECK(en >= 150 && ru >= 150);
    MT_CHECK(recoveredEn * 10 >= en * 9);
    MT_CHECK(recoveredRu * 10 >= ru * 9);
}

MT_TEST(automatic_layout_handles_oem_letters_and_conservative_guards) {
    LayoutWord result;
    for (const std::wstring_view word : {L"больше", L"юбка", L"выход", L"подъезд", L"жизнь", L"мэру", L"ёлка", L"вьюга"}) {
        std::wstring mistyped;
        for (const auto ch : word) mistyped += layoutLetter(ch, TypingLayout::Russian);
        const bool fixed = guessLayout(mistyped, TypingLayout::English, result) && result.view() == word;
        MT_CHECK(fixed);
    }
    for (const std::wstring_view word : {L"ghbdtn2", L"ghbdtn.ru", L"C:\\ghbdtn", L"ghbdtn/api", L"a@ghbdtn", L"ghbDtn",
        L"PLTC", L"ghb_dtn", L"ghb-dtn", L"ghbdtn()", L"report.txt", L"hello", L"v", L"ip", L"ds", L"lf"}) {
        MT_CHECK(!guessLayout(word, TypingLayout::English, result));
        MT_CHECK(result.view().empty());
    }
    MT_CHECK(guessLayout(L"ghbdtn!", TypingLayout::English, result) && result.view() == L"привет!");
    MT_CHECK(guessLayout(L"вщтэе", TypingLayout::Russian, result) && result.view() == L"don't");
    MT_CHECK(!guessLayout(L"мир", TypingLayout::Russian, result));
    MT_CHECK(!guessLayout(L"ghbdtn", TypingLayout::Unknown, result));
}

MT_TEST(automatic_layout_knows_ordinary_words_and_their_forms) {
    MT_CHECK(LayoutWords::shared().loaded());
    LayoutWord result;
    for (const std::wstring_view word : {L"иногда", L"делает", L"считывает", L"пишу", L"фразу", L"буквы", L"менять", L"программах",
        L"переключаешь", L"загуглить", L"предпросмотр", L"это", L"так", L"как", L"надо", L"видишь", L"елка"}) {
        std::wstring mistyped;
        for (const auto ch : word) mistyped += layoutLetter(ch, TypingLayout::Russian);
        const bool fixed = guessLayout(mistyped, TypingLayout::English, result) && result.view() == word;
        MT_CHECK(fixed);
    }
    for (const std::wstring_view word : {L"yesterday", L"github", L"keyboard", L"the", L"writing"}) {
        std::wstring mistyped;
        for (const auto ch : word) mistyped += layoutLetter(ch, TypingLayout::English);
        MT_CHECK(judgeLayout(mistyped, TypingLayout::Russian, result) != LayoutGuess::No);
        MT_CHECK(result.view() == word);
    }
    MT_EQ(judgeLayout(L"f", TypingLayout::English, result), LayoutGuess::Maybe);
    MT_EQ(judgeLayout(L"yt", TypingLayout::English, result), LayoutGuess::Maybe);
    MT_CHECK(judgeLayout(L"yt,", TypingLayout::English, result) == LayoutGuess::Maybe && result.view() == L"не,");
    for (const std::wstring_view word : {L"kubectl", L"nginx", L"xiaomi", L"hyundai", L"rect", L"hwnd", L"stdout", L"wchar", L"https"})
        MT_EQ(judgeLayout(word, TypingLayout::English, result), LayoutGuess::No);
}

MT_TEST(layout_words_reject_missing_and_damaged_files) {
    const auto path = std::filesystem::temp_directory_path() / (L"mt-layout-words-" + std::to_wstring(GetCurrentProcessId()) + L".bin");
    std::filesystem::remove(path);
    MT_CHECK(!LayoutWords(path).loaded());
    for (const std::size_t size : {0u, 8u, 20u, 80000u}) {
        std::ofstream(path, std::ios::binary) << std::string(size, 'M');
        const LayoutWords words(path);
        MT_CHECK(!words.loaded() && !words.knows(L"иногда", TypingLayout::Russian) && !words.cost(L"hello", TypingLayout::English));
    }
    std::filesystem::remove(path);
}
