// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "TranslationAssets.h"

namespace veyra::ui {
namespace asr {

inline constexpr int sampleRate = 16000;
inline constexpr int inputRate = 48000;
inline constexpr int modelCount = 2;

enum Model { Parakeet, Whisper };
QString root(const QString& dataDirectory);
std::span<const ModelAsset> assets(int model);
const ModelAsset* installedRuntime(const QString& folder, bool contents);
// sherpa-onnx's runtime folder, which holds the onnxruntime.dll the voice uses too.
const ModelAsset& runtimeAsset();
// Silero VAD, which the voice uses too to keep only speech when it listens to the game.
const ModelAsset& vadAsset();
bool verify(const QString& root, int model, bool contents);
QString whisperLanguage(const QString& language);

}
}
