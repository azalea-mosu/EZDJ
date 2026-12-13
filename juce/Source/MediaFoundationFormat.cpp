#include "MediaFoundationFormat.h"

#if JUCE_WINDOWS

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#include <mutex>
#include <vector>

namespace ezdj
{
using Microsoft::WRL::ComPtr;

namespace
{
    bool startMediaFoundation()
    {
        static std::once_flag once;
        static bool ok = false;
        std::call_once (once, [] { ok = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE)); });
        return ok;
    }

    constexpr double kHundredNs = 10000000.0; // Media Foundation の時刻の単位（100ns）

    class MediaFoundationReader : public juce::AudioFormatReader
    {
    public:
        MediaFoundationReader (juce::InputStream* in, const juce::File& file)
            : juce::AudioFormatReader (in, "Media Foundation")
        {
            const HRESULT co = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
            comInitialised = SUCCEEDED (co); // RPC_E_CHANGED_MODE なら既に別モードで初期化済み（解除しない）

            if (! startMediaFoundation())
                return;
            if (FAILED (MFCreateSourceReaderFromURL (file.getFullPathName().toWideCharPointer(), nullptr, &reader)))
                return;

            // 最初の音声ストリームだけを 32bit float PCM で取り出す
            reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
            if (FAILED (reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
                return;

            ComPtr<IMFMediaType> wanted;
            if (FAILED (MFCreateMediaType (&wanted)))
                return;
            wanted->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            wanted->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_Float);
            if (FAILED (reader->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, wanted.Get())))
                return;

            ComPtr<IMFMediaType> actual;
            if (FAILED (reader->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actual)))
                return;
            UINT32 ch = 0, sr = 0;
            actual->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &ch);
            actual->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr);
            if (ch == 0 || sr == 0)
                return;

            PROPVARIANT var;
            PropVariantInit (&var);
            if (FAILED (reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var)))
                return;
            const auto duration = (double) var.uhVal.QuadPart;
            PropVariantClear (&var);

            numChannels = ch;
            sampleRate = sr;
            bitsPerSample = 32;
            usesFloatingPointData = true;
            lengthInSamples = (juce::int64) (duration / kHundredNs * sr + 0.5);
            ok = lengthInSamples > 0;
        }

        ~MediaFoundationReader() override
        {
            reader = nullptr; // COM を解除する前に解放する
            if (comInitialised)
                CoUninitialize();
        }

        bool isOk() const { return ok; }
        void detachInput() { input = nullptr; } // 開けなかった時にストリームを呼び出し元へ返す

        bool readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                          juce::int64 startSampleInFile, int numSamples) override
        {
            if (startSampleInFile != position)
                seekTo (startSampleInFile);

            const int ch = (int) numChannels;
            int done = 0;
            while (done < numSamples)
            {
                auto available = (int) ((pending.size() - pendingPos) / (size_t) ch);
                if (available == 0)
                {
                    if (! decodeMore())
                        break;
                    continue;
                }
                const int n = juce::jmin (available, numSamples - done);
                for (int c = 0; c < numDestChannels; ++c)
                {
                    if (destChannels[c] == nullptr)
                        continue;
                    auto* dest = reinterpret_cast<float*> (destChannels[c]) + startOffsetInDestBuffer + done;
                    const float* src = pending.data() + pendingPos + (size_t) juce::jmin (c, ch - 1);
                    for (int i = 0; i < n; ++i)
                        dest[i] = src[(size_t) i * (size_t) ch];
                }
                pendingPos += (size_t) n * (size_t) ch;
                done += n;
                position += n;
            }

            // ファイルの終わりより先は無音
            if (done < numSamples)
                for (int c = 0; c < numDestChannels; ++c)
                    if (destChannels[c] != nullptr)
                        juce::FloatVectorOperations::clear (reinterpret_cast<float*> (destChannels[c]) + startOffsetInDestBuffer + done,
                                                            numSamples - done);
            return true;
        }

    private:
        // 次の塊をデコードして pending に足す。終わりなら false
        bool decodeMore()
        {
            if (endOfStream || reader == nullptr)
                return false;

            for (;;)
            {
                DWORD flags = 0;
                LONGLONG timestamp = 0;
                ComPtr<IMFSample> sample;
                if (FAILED (reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, &timestamp, &sample)))
                {
                    endOfStream = true;
                    return false;
                }
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                {
                    endOfStream = true;
                    return false;
                }
                if (sample == nullptr)
                    continue; // ストリームの区切りなど

                ComPtr<IMFMediaBuffer> buffer;
                if (FAILED (sample->ConvertToContiguousBuffer (&buffer)))
                    continue;
                BYTE* data = nullptr;
                DWORD bytes = 0;
                if (FAILED (buffer->Lock (&data, nullptr, &bytes)))
                    continue;

                // 使い終わった分を捨ててから足す
                pending.erase (pending.begin(), pending.begin() + (std::ptrdiff_t) pendingPos);
                pendingPos = 0;
                const auto* f = reinterpret_cast<const float*> (data);
                const size_t count = bytes / sizeof (float);
                const size_t before = pending.size();
                pending.insert (pending.end(), f, f + count);
                buffer->Unlock();

                // シーク直後は、狙った位置より手前の分を読み飛ばす
                if (seekTarget >= 0)
                {
                    const auto chunkStart = (juce::int64) ((double) timestamp / kHundredNs * sampleRate + 0.5);
                    const auto frames = (juce::int64) ((pending.size() - before) / numChannels);
                    if (chunkStart + frames <= seekTarget)
                    {
                        pending.resize (before);
                        continue;
                    }
                    const auto skip = juce::jmax ((juce::int64) 0, seekTarget - chunkStart);
                    pendingPos = before + (size_t) skip * numChannels;
                    // 狙った位置より後から始まった場合は、その分を無音で埋めて位置を合わせる
                    if (chunkStart > seekTarget)
                        pending.insert (pending.begin() + (std::ptrdiff_t) before,
                                        (size_t) (chunkStart - seekTarget) * numChannels, 0.0f);
                    seekTarget = -1;
                }
                return true;
            }
        }

        void seekTo (juce::int64 sample)
        {
            pending.clear();
            pendingPos = 0;
            endOfStream = false;
            position = sample;
            seekTarget = sample;
            if (reader == nullptr)
                return;

            PROPVARIANT var;
            PropVariantInit (&var);
            var.vt = VT_I8;
            var.hVal.QuadPart = (LONGLONG) ((double) sample / sampleRate * kHundredNs);
            reader->SetCurrentPosition (GUID_NULL, var);
            PropVariantClear (&var);
        }

        ComPtr<IMFSourceReader> reader;
        std::vector<float> pending; // デコード済み（インターリーブ）
        size_t pendingPos = 0;
        juce::int64 position = 0;   // 次に readSamples で返すサンプル位置
        juce::int64 seekTarget = -1;
        bool endOfStream = false;
        bool comInitialised = false;
        bool ok = false;
    };
} // namespace

MediaFoundationAudioFormat::MediaFoundationAudioFormat()
    : juce::AudioFormat ("Media Foundation", ".m4a .aac .mp4 .mov .3gp")
{
}

juce::AudioFormatReader* MediaFoundationAudioFormat::createReaderFor (juce::InputStream* in, bool deleteStreamIfOpeningFails)
{
    // Media Foundation はファイルのパスから開くので、ファイルのストリームだけ扱う
    auto* fileStream = dynamic_cast<juce::FileInputStream*> (in);
    if (fileStream == nullptr)
    {
        if (deleteStreamIfOpeningFails)
            delete in;
        return nullptr;
    }

    const auto file = fileStream->getFile();
    auto r = std::make_unique<MediaFoundationReader> (in, file); // 以降 in は r が持つ
    if (r->isOk())
        return r.release();

    if (! deleteStreamIfOpeningFails)
        r->detachInput();
    return nullptr;
}
} // namespace ezdj

#else

namespace ezdj
{
MediaFoundationAudioFormat::MediaFoundationAudioFormat() : juce::AudioFormat ("Media Foundation", "") {}
juce::AudioFormatReader* MediaFoundationAudioFormat::createReaderFor (juce::InputStream* in, bool deleteStreamIfOpeningFails)
{
    if (deleteStreamIfOpeningFails)
        delete in;
    return nullptr;
}
} // namespace ezdj

#endif
