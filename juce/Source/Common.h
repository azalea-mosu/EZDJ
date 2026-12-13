#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

namespace ezdj
{
// ソース中の日本語（UTF-8 リテラル）を juce::String にする
inline juce::String jp (const char* utf8) { return juce::String::fromUTF8 (utf8); }

namespace colours
{
    const juce::Colour bg      { 0xff0d0f14 };
    const juce::Colour topbar  { 0xff10131a };
    const juce::Colour panel   { 0xff161a22 };
    const juce::Colour panel2  { 0xff1d222c };
    const juce::Colour wave    { 0xff0a0c10 };
    const juce::Colour line    { 0xff2a303c };
    const juce::Colour text    { 0xffe6e9ef };
    const juce::Colour dim     { 0xff8a93a6 };
    const juce::Colour deckA   { 0xff3ec6ff };
    const juce::Colour deckB   { 0xffff7a59 };
    const juce::Colour good    { 0xff3ddc84 };
    const juce::Colour warn    { 0xfff5c542 };
    const juce::Colour bad     { 0xffff5470 };

    inline juce::Colour forDeck (int index) { return index == 0 ? deckA : deckB; }
}

inline juce::String formatTime (double seconds)
{
    if (! std::isfinite (seconds) || seconds < 0.0)
        seconds = 0.0;
    const auto minutes = (int) (seconds / 60.0);
    const auto rest = seconds - minutes * 60.0;
    return juce::String (minutes) + ":" + juce::String (rest, 1).paddedLeft ('0', 4);
}
} // namespace ezdj
