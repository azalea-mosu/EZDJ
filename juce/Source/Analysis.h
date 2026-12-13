#pragma once

#include "Music.h"

#include <vector>

namespace ezdj
{
// 曲の解析（キー・転調・BPM・テンポ変化）。Electron 版 js/analysis-core.js の移植
namespace analysis
{
    struct Result
    {
        std::vector<KeySection> keyMap;        // 1 つなら転調なし（ranking に候補が入る）
        std::vector<TempoSection> tempoMap;    // 空なら BPM を検出できなかった
    };

    // mono: モノラルの音声（任意のサンプルレート）
    Result analyze (const float* mono, size_t numSamples, double sampleRate);
} // namespace analysis
} // namespace ezdj
