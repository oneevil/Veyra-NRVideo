// SPDX-License-Identifier: GPL-3.0-only
#include "ShortReplies.h"
#include "Utf8.h"

#include <string>

namespace veyra::tts {
namespace {

struct Reply { std::u32string_view word; char32_t mark; std::string_view narrator; uint32_t seed; };

// Word (lower case, ё as е), its closing mark, narrator, seed. Picked with Whisper large-v3-turbo: 40 replies x 22 narrators,
// the misheard ones tried with 12 seeds, the pick checked again at other paces and manners.
constexpr Reply replies[]{
#include "ShortReplies.inc"
};

} // namespace

uint32_t shortReplySeed(std::u32string_view line, std::string_view narrator) {
    std::u32string word;
    char32_t mark = U'.';
    for (const char32_t c : line) {
        if (isLetter(c)) {
            const char32_t l = toLower(c);
            word.push_back(l == U'ё' ? U'е' : l);
            if (word.size() > 16) return 0;
        } else if (c == U'!' || c == U'?') {
            if (mark != U'!') mark = c; // "Что?!" is said as an exclamation
        } else if (!isSpace(c) && c != U'.' && c != U'…' && c != U'+') {
            return 0;
        } else if (isSpace(c) && !word.empty()) {
            word.push_back(U' '); // letters after it: more than one word, not a short reply
        }
    }
    while (!word.empty() && word.back() == U' ') word.pop_back();
    if (word.empty() || word.find(U' ') != std::u32string::npos) return 0;
    for (const auto& r : replies)
        if (r.mark == mark && r.narrator == narrator && r.word == word) return r.seed;
    return 0;
}

} // namespace veyra::tts
