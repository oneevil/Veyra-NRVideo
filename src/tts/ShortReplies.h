// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// One-word replies ("Ага!", "Стой!"): with so little text the voice depends on its starting noise
// and now and then swallows a letter or says another word. For the replies and narrators where the
// usual noise was heard wrong by a speech recogniser, another noise that is heard right.
#include <cstdint>
#include <string_view>

namespace veyra::tts {

// The noise seed for this line said by this narrator (Narrators.h id); 0: the usual one.
uint32_t shortReplySeed(std::u32string_view line, std::string_view narrator);

} // namespace veyra::tts
