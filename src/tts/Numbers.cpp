// SPDX-License-Identifier: GPL-3.0-only
#include "Numbers.h"
#include "Utf8.h"

#include <array>
#include <cstdint>
#include <initializer_list>

namespace veyra::tts {
namespace {

std::u32string u(std::string_view utf8) { return decodeUtf8(utf8); }

void join(std::u32string& out, const std::u32string& word) {
    if (word.empty()) return;
    if (!out.empty()) out.push_back(U' ');
    out += word;
}

// --- Russian -------------------------------------------------------------------------

// 0..999 in words; `feminine`: "одна", "две" (тысяча is feminine).
std::u32string russianHundreds(int n, bool feminine) {
    static const std::array<const char*, 10> hundreds{"", "сто", "двести", "триста", "четыреста", "пятьсот",
                                                       "шестьсот", "семьсот", "восемьсот", "девятьсот"};
    static const std::array<const char*, 10> tens{"", "", "двадцать", "тридцать", "сорок", "пятьдесят",
                                                   "шестьдесят", "семьдесят", "восемьдесят", "девяносто"};
    static const std::array<const char*, 20> ones{"", "один", "два", "три", "четыре", "пять", "шесть", "семь",
                                                   "восемь", "девять", "десять", "одиннадцать", "двенадцать",
                                                   "тринадцать", "четырнадцать", "пятнадцать", "шестнадцать",
                                                   "семнадцать", "восемнадцать", "девятнадцать"};
    std::u32string out;
    join(out, u(hundreds[n / 100]));
    const int rest = n % 100;
    if (rest >= 20) {
        join(out, u(tens[rest / 10]));
        const int one = rest % 10;
        if (one == 1 && feminine) join(out, u("одна"));
        else if (one == 2 && feminine) join(out, u("две"));
        else join(out, u(ones[one]));
    } else if (rest == 1 && feminine) {
        join(out, u("одна"));
    } else if (rest == 2 && feminine) {
        join(out, u("две"));
    } else {
        join(out, u(ones[rest]));
    }
    return out;
}

// The form of a noun after n: 1 -> one, 2..4 -> few, else many ("тысяча", "тысячи", "тысяч").
const char* plural(uint64_t n, const char* one, const char* few, const char* many) {
    const auto last2 = n % 100, last = n % 10;
    if (last2 >= 11 && last2 <= 14) return many;
    if (last == 1) return one;
    if (last >= 2 && last <= 4) return few;
    return many;
}

std::u32string russianInteger(uint64_t n, bool feminine = false) {
    if (n == 0) return u("ноль");
    struct Scale { uint64_t value; const char *one, *few, *many; bool feminine; };
    static const std::array<Scale, 4> scales{{
        {1000000000000ull, "триллион", "триллиона", "триллионов", false},
        {1000000000ull, "миллиард", "миллиарда", "миллиардов", false},
        {1000000ull, "миллион", "миллиона", "миллионов", false},
        {1000ull, "тысяча", "тысячи", "тысяч", true},
    }};
    std::u32string out;
    for (const auto& scale : scales) {
        const auto count = n / scale.value;
        n %= scale.value;
        if (!count) continue;
        join(out, russianHundreds(int(count), scale.feminine));
        join(out, u(plural(count, scale.one, scale.few, scale.many)));
    }
    join(out, russianHundreds(int(n), feminine));
    return out;
}

// --- English -------------------------------------------------------------------------

std::u32string englishHundreds(int n) {
    static const std::array<const char*, 20> ones{"", "one", "two", "three", "four", "five", "six", "seven",
                                                   "eight", "nine", "ten", "eleven", "twelve", "thirteen",
                                                   "fourteen", "fifteen", "sixteen", "seventeen", "eighteen",
                                                   "nineteen"};
    static const std::array<const char*, 10> tens{"", "", "twenty", "thirty", "forty", "fifty", "sixty",
                                                   "seventy", "eighty", "ninety"};
    std::u32string out;
    if (n >= 100) {
        join(out, u(ones[n / 100]));
        join(out, u("hundred"));
    }
    const int rest = n % 100;
    if (rest >= 20) {
        std::string word = tens[rest / 10];
        if (rest % 10) word += std::string("-") + ones[rest % 10];
        join(out, u(word));
    } else {
        join(out, u(ones[rest]));
    }
    return out;
}

std::u32string englishInteger(uint64_t n) {
    if (n == 0) return u("zero");
    struct Scale { uint64_t value; const char* name; };
    static const std::array<Scale, 4> scales{{{1000000000000ull, "trillion"}, {1000000000ull, "billion"},
                                              {1000000ull, "million"}, {1000ull, "thousand"}}};
    std::u32string out;
    for (const auto& scale : scales) {
        const auto count = n / scale.value;
        n %= scale.value;
        if (!count) continue;
        join(out, englishHundreds(int(count)));
        join(out, u(scale.name));
    }
    join(out, englishHundreds(int(n)));
    return out;
}

bool parse(std::u32string_view digits, uint64_t& value) {
    if (digits.empty() || digits.size() > 15) return false;
    value = 0;
    for (const char32_t c : digits) {
        if (!isDigit(c)) return false;
        value = value * 10 + uint64_t(c - U'0');
    }
    return true;
}

std::u32string digitByDigit(std::u32string_view digits, bool russian) {
    std::u32string out;
    for (const char32_t c : digits)
        if (isDigit(c)) join(out, russian ? russianInteger(uint64_t(c - U'0')) : englishInteger(uint64_t(c - U'0')));
    return out;
}

// Whether the integer text[begin, end) counts a feminine noun, judged by the word after it:
// after 1 a feminine noun ends in а/я ("одна минута"), after 2 in ы/и ("две машины"), where a
// masculine or neuter one would end otherwise ("один патрон", "два патрона", "два окна").
bool countsFeminine(std::u32string_view text, size_t begin, size_t end) {
    const auto last2 = end - begin >= 2 ? (text[end - 2] - U'0') * 10 + (text[end - 1] - U'0') : 0;
    const int last = int(text[end - 1] - U'0');
    if ((last != 1 && last != 2) || (last2 >= 11 && last2 <= 12)) return false;
    if (end < text.size() && (text[end] == U'.' || text[end] == U',') && end + 1 < text.size() && isDigit(text[end + 1]))
        return false; // a decimal
    size_t at = end;
    while (at < text.size() && isSpace(text[at])) ++at;
    size_t wordEnd = at;
    while (wordEnd < text.size() && isCyrillic(text[wordEnd])) ++wordEnd;
    if (wordEnd - at < 2) return false;
    const char32_t ending = toLower(text[wordEnd - 1]);
    return last == 1 ? (ending == U'а' || ending == U'я') : (ending == U'ы' || ending == U'и');
}

// --- Numbers with a Russian ending ("45-го", "4-й", "90-х", "5-ти") ---------------------

// An ordinal's ending, by gender and case. The oblique feminine ("на 4-й") is one form.
enum class Case { Masculine, Genitive, Dative, Instrumental, Prepositional, Feminine, FeminineOblique,
                  FeminineAccusative, Neuter, Plural, PluralGenitive, PluralInstrumental };

const char* hardEnding(Case c) {
    switch (c) {
    case Case::Masculine: return "ый";
    case Case::Genitive: return "ого";
    case Case::Dative: return "ому";
    case Case::Instrumental: return "ым";
    case Case::Prepositional: return "ом";
    case Case::Feminine: return "ая";
    case Case::FeminineOblique: return "ой";
    case Case::FeminineAccusative: return "ую";
    case Case::Neuter: return "ое";
    case Case::Plural: return "ые";
    case Case::PluralGenitive: return "ых";
    case Case::PluralInstrumental: return "ыми";
    }
    return "";
}
// "третий" alone among the numbers declines softly.
const char* thirdEnding(Case c) {
    switch (c) {
    case Case::Masculine: return "ий";
    case Case::Genitive: return "ьего";
    case Case::Dative: return "ьему";
    case Case::Instrumental: return "ьим";
    case Case::Prepositional: return "ьем";
    case Case::Feminine: return "ья";
    case Case::FeminineOblique: return "ьей";
    case Case::FeminineAccusative: return "ью";
    case Case::Neuter: return "ье";
    case Case::Plural: return "ьи";
    case Case::PluralGenitive: return "ьих";
    case Case::PluralInstrumental: return "ьими";
    }
    return "";
}

// The genitive a number takes inside a compound ordinal: "двух|тысячный", "сорока|миллионный".
std::u32string compoundPart(int n) {
    static const std::array<const char*, 20> ones{"", "одно", "двух", "трёх", "четырёх", "пяти", "шести", "семи",
        "восьми", "девяти", "десяти", "одиннадцати", "двенадцати", "тринадцати", "четырнадцати", "пятнадцати",
        "шестнадцати", "семнадцати", "восемнадцати", "девятнадцати"};
    static const std::array<const char*, 10> tens{"", "", "двадцати", "тридцати", "сорока", "пятидесяти",
        "шестидесяти", "семидесяти", "восьмидесяти", "девяносто"};
    static const std::array<const char*, 10> hundreds{"", "сто", "двухсот", "трёхсот", "четырёхсот", "пятисот",
        "шестисот", "семисот", "восьмисот", "девятисот"};
    auto out = u(hundreds[n / 100]);
    const int rest = n % 100;
    if (rest < 20) return out + u(ones[rest]);
    return out + u(tens[rest / 10]) + u(ones[rest % 10]);
}

std::u32string russianOrdinal(uint64_t n, Case c) {
    static const std::array<const char*, 20> ones{"нулев", "перв", "втор", "трет", "четвёрт", "пят", "шест", "седьм",
        "восьм", "девят", "десят", "одиннадцат", "двенадцат", "тринадцат", "четырнадцат", "пятнадцат",
        "шестнадцат", "семнадцат", "восемнадцат", "девятнадцат"};
    static const std::array<const char*, 10> tens{"", "", "двадцат", "тридцат", "сороков", "пятидесят",
        "шестидесят", "семидесят", "восьмидесят", "девяност"};
    static const std::array<const char*, 10> hundreds{"", "сот", "двухсот", "трёхсот", "четырёхсот", "пятисот",
        "шестисот", "семисот", "восьмисот", "девятисот"};
    // Only the last word is an ordinal; what stands before it is said as a plain number.
    std::u32string before, stem;
    bool stressedEnding = false, third = false;
    const auto lead = [&](uint64_t value) { if (value) before = russianInteger(value); };
    const int last2 = int(n % 100), last3 = int(n % 1000);
    if (n == 0 || (last2 > 0 && (last2 < 20 || last2 % 10))) {
        const int word = last2 < 20 ? last2 : last2 % 10;
        lead(n - uint64_t(word));
        stem = u(ones[word]);
        third = word == 3;
        stressedEnding = word == 0 || word == 2 || (word >= 6 && word <= 8);
    } else if (last2) {
        lead(n - uint64_t(last2));
        stem = u(tens[last2 / 10]);
        stressedEnding = last2 == 40;
    } else if (last3) {
        lead(n - uint64_t(last3));
        stem = u(hundreds[last3 / 100]);
    } else {
        struct Scale { uint64_t value; const char* stem; };
        static const std::array<Scale, 3> scales{{{1000ull, "тысячн"}, {1000000ull, "миллионн"}, {1000000000ull, "миллиардн"}}};
        const Scale* scale = &scales[0];
        for (const auto& s : scales) if (n % s.value == 0) scale = &s;
        const int count = int(n / scale->value % 1000);
        lead(n - uint64_t(count) * scale->value);
        stem = (count == 1 ? std::u32string{} : compoundPart(count)) + u(scale->stem);
    }
    std::u32string ending = u(third ? thirdEnding(c) : hardEnding(c));
    if (c == Case::Masculine && stressedEnding) ending = U"ой"; // второй, шестой, сороковой
    auto out = before;
    join(out, stem + ending);
    return out;
}

// "двух", "пяти", "сорока": a count in the genitive ("из 2-х", "до 5-ти"), up to 99.
std::u32string genitiveCount(int n) {
    if (n < 20 || n % 10 == 0) return n == 1 ? U"одного" : n == 90 ? U"девяноста" : compoundPart(n);
    auto out = compoundPart(n - n % 10);
    if (n / 10 == 9) out = U"девяноста";
    join(out, n % 10 == 1 ? std::u32string(U"одного") : compoundPart(n % 10));
    return out;
}

// The word before text[at], in lower case (empty when a mark or the start of the text stands there).
std::u32string wordBefore(std::u32string_view text, size_t at) {
    size_t end = at;
    while (end > 0 && isSpace(text[end - 1])) --end;
    size_t begin = end;
    while (begin > 0 && isCyrillic(text[begin - 1])) --begin;
    return toLower(text.substr(begin, end - begin));
}
std::u32string wordAfter(std::u32string_view text, size_t at) {
    while (at < text.size() && isSpace(text[at])) ++at;
    size_t end = at;
    while (end < text.size() && isCyrillic(text[end])) ++end;
    return toLower(text.substr(at, end - at));
}
bool oneOf(std::u32string_view word, std::initializer_list<std::u32string_view> list) {
    for (const auto w : list) if (w == word) return true;
    return false;
}

// The number text[begin, end) with the ending written to it, as words; `next`: where the ending
// stops. Empty when there is no such ending ("5км", "3-комнатная").
std::u32string withEnding(std::u32string_view text, size_t begin, size_t end, size_t& next) {
    size_t at = end;
    if (at < text.size() && (text[at] == U'-' || text[at] == U'‑' || text[at] == U'–')) ++at;
    const bool hyphen = at != end;
    size_t stop = at;
    while (stop < text.size() && isLetter(text[stop])) ++stop;
    if (stop == at || stop - at > 3) return {};
    // A bare letter with no hyphen is a unit or a label ("5м", "5 х", "4е"), not an ending.
    if (!hyphen && stop - at < 2) return {};
    // Nothing more of a word after it, with a hyphen or a digit ("5-й-то" is not worth guessing at).
    if (stop < text.size() && isDigit(text[stop])) return {};
    uint64_t n = 0;
    if (end - begin > 9 || !parse(text.substr(begin, end - begin), n)) return {};
    const auto ending = toLower(text.substr(at, stop - at));
    const auto before = wordBefore(text, begin), after = wordAfter(text, stop);
    // "Of two", "up to five": a count, not an ordinal.
    if (n >= 1 && n < 100) {
        if (oneOf(ending, {U"ти", U"ми"}) && n >= 5) return next = stop, genitiveCount(int(n));
        if (oneOf(ending, {U"х", U"ух", U"ёх", U"ех"}) && n >= 2 && n <= 4) return next = stop, genitiveCount(int(n));
        if (ending == U"ть" && n >= 5) return next = stop, russianInteger(n);
    }
    Case c;
    const bool place = oneOf(before, {U"в", U"во", U"на", U"о", U"об", U"при"}); // "в 5-м классе"
    if (oneOf(ending, {U"й", U"ый", U"ий", U"ой"})) {
        // "4-й этаж" - "на 4-й странице", "после 4-й попытки": a preposition and a feminine noun
        // in an oblique case after it (one that ends as no masculine noun in the nominative does).
        const bool preposition = place || oneOf(before, {U"с", U"со", U"к", U"ко", U"из", U"от", U"до", U"у", U"без",
            U"для", U"после", U"около", U"возле", U"по", U"за", U"перед", U"под", U"над", U"между"});
        const char32_t last = after.empty() ? U' ' : after.back();
        const bool oblique = last == U'е' || last == U'и' || last == U'ы' || after.ends_with(U"ой") || after.ends_with(U"ей");
        c = preposition && oblique ? Case::FeminineOblique : Case::Masculine;
        // Written out in full it says so itself: only 2, 6, 7, 8, 40 have "-ой" in the masculine.
        if (ending == U"ой" && !(n == 0 || n % 100 == 40 || (n % 100 / 10 != 1 && oneOf(std::u32string(1, char32_t(U'0' + n % 10)), {U"2", U"6", U"7", U"8"}))))
            c = Case::FeminineOblique;
    } else if (oneOf(ending, {U"го", U"ого", U"его"})) c = Case::Genitive;
    else if (oneOf(ending, {U"му", U"ому", U"ему"})) c = Case::Dative;
    else if (oneOf(ending, {U"ым", U"им"})) c = Case::Instrumental;
    else if (oneOf(ending, {U"ом", U"ем"})) c = Case::Prepositional;
    else if (ending == U"м") c = place ? Case::Prepositional : Case::Instrumental;
    else if (oneOf(ending, {U"я", U"ая", U"ья"})) c = Case::Feminine;
    else if (oneOf(ending, {U"ю", U"ую", U"ью"})) c = Case::FeminineAccusative;
    else if (oneOf(ending, {U"е", U"ое", U"ье"})) {
        // "90-е", "2000-е годы": decades; otherwise a neuter ("1-е место").
        c = after.starts_with(U"год") || (n >= 10 && n % 10 == 0 && !after.ends_with(U"о") && !after.ends_with(U"е"))
            ? Case::Plural : Case::Neuter;
    } else if (oneOf(ending, {U"ые", U"ие", U"ьи"})) c = Case::Plural;
    else if (oneOf(ending, {U"х", U"ых", U"их"})) c = Case::PluralGenitive;
    else if (oneOf(ending, {U"ми", U"ыми", U"ими"})) c = Case::PluralInstrumental;
    else return {};
    next = stop;
    return russianOrdinal(n, c);
}

} // namespace

std::u32string russianNumber(std::u32string_view digits, bool feminine) {
    const auto separator = digits.find_first_of(U".,");
    const auto whole = digits.substr(0, separator);
    uint64_t integer = 0;
    if (!parse(whole, integer)) return digitByDigit(digits, true);
    if (separator == std::u32string_view::npos) return russianInteger(integer, feminine);
    auto fraction = digits.substr(separator + 1);
    uint64_t part = 0;
    if (fraction.size() > 3 || !parse(fraction, part)) {
        auto out = russianInteger(integer);
        join(out, u("точка"));
        join(out, digitByDigit(fraction, true));
        return out;
    }
    // "две целых пять десятых": the fraction's denominator agrees with its numerator.
    auto out = russianInteger(integer, true);
    join(out, u(plural(integer, "целая", "целых", "целых")));
    join(out, russianInteger(part, true));
    switch (fraction.size()) {
    case 1: join(out, u(plural(part, "десятая", "десятых", "десятых"))); break;
    case 2: join(out, u(plural(part, "сотая", "сотых", "сотых"))); break;
    default: join(out, u(plural(part, "тысячная", "тысячных", "тысячных"))); break;
    }
    return out;
}

std::u32string englishNumber(std::u32string_view digits) {
    const auto separator = digits.find_first_of(U".,");
    uint64_t integer = 0;
    if (!parse(digits.substr(0, separator), integer)) return digitByDigit(digits, false);
    auto out = englishInteger(integer);
    if (separator != std::u32string_view::npos) {
        join(out, u("point"));
        join(out, digitByDigit(digits.substr(separator + 1), false));
    }
    return out;
}

std::u32string spellNumbers(std::u32string_view text, bool russian) {
    std::u32string out;
    out.reserve(text.size() * 2);
    for (size_t i = 0; i < text.size();) {
        if (!isDigit(text[i])) {
            out.push_back(text[i++]);
            continue;
        }
        size_t end = i;
        while (end < text.size() && isDigit(text[end])) ++end;
        // A decimal separator counts only between digits ("3.5"), not at a sentence end ("14.").
        if (end + 1 < text.size() && (text[end] == U'.' || text[end] == U',') && isDigit(text[end + 1])) {
            ++end;
            while (end < text.size() && isDigit(text[end])) ++end;
        }
        size_t next = end;
        std::u32string ordinal;
        if (russian) ordinal = withEnding(text, i, end, next);
        if (!ordinal.empty()) {
            if (!out.empty() && isLetter(out.back())) out.push_back(U' ');
            out += ordinal;
            i = next;
            continue;
        }
        const auto words = russian ? russianNumber(text.substr(i, end - i), countsFeminine(text, i, end))
                                   : englishNumber(text.substr(i, end - i));
        // Keep words apart from letters glued to the number ("5км" -> "пять км").
        if (!out.empty() && isLetter(out.back())) out.push_back(U' ');
        out += words;
        if (end < text.size() && isLetter(text[end])) out.push_back(U' ');
        i = end;
    }
    return out;
}

} // namespace veyra::tts
