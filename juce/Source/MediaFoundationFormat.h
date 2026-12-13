#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace ezdj
{
/*
    Windows 標準の Media Foundation で音声を読む形式。
    JUCE だけでは Windows で読めない AAC / ALAC（iTunes で買った .m4a など）や、
    動画ファイル（.mp4 / .mov）の音声を読み込むために使う。読み込み専用。
*/
class MediaFoundationAudioFormat : public juce::AudioFormat
{
public:
    MediaFoundationAudioFormat();

    juce::Array<int> getPossibleSampleRates() override  { return {}; }
    juce::Array<int> getPossibleBitDepths() override    { return {}; }
    bool canDoStereo() override                         { return true; }
    bool canDoMono() override                           { return true; }
    bool isCompressed() override                        { return true; }

    juce::AudioFormatReader* createReaderFor (juce::InputStream* sourceStream,
                                              bool deleteStreamIfOpeningFails) override;

    std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>&,
                                                              const juce::AudioFormatWriterOptions&) override
    {
        return nullptr;
    }
};

// コピー防止（DRM）付きで、どの DJ ソフトでも読めないファイルか
inline bool isProtectedMediaFile (const juce::File& f)
{
    return f.hasFileExtension (".m4p");
}
} // namespace ezdj
