#pragma once

// Changes the key of an audio file without changing its tempo (for the reference music).
//
// Offline: reads the whole file and writes a new one (32-bit float WAV, same length, same
// sample rate, at most 2 channels), so playback costs nothing extra. Uses Signalsmith Stretch
// (MIT licence). The output is aligned with the input: a note at 10 s stays at 10 s.

#include <juce_audio_formats/juce_audio_formats.h>

#include <functional>

namespace gsp::studio
{

// progress gets 0..1 and returns false to cancel. Writes to a temporary file first, so `out`
// is either complete or untouched. Safe to run on a background thread.
bool renderTransposed (const juce::File& in, const juce::File& out, double semitones,
                       juce::AudioFormatManager& formats, juce::String& error,
                       const std::function<bool (double)>& progress = {});

// "+2 (1 tom acima)", "-1 (meio tom abaixo)", "0 (tom original)"
juce::String describeSemitones (int semitones);

} // namespace gsp::studio
