#pragma once

// Automatic mastering of the exported mix (offline, the whole song at once).
//
//   1. clean-up EQ: low cut at 30 Hz, a little less mud at 250 Hz, a little more air at 10 kHz
//   2. glue compressor: stereo linked, 2:1, slow attack; its threshold follows the song
//      (about 2-3 dB of reduction on the loudest parts, whatever the mix level)
//   3. gain + true-peak limiter: integrated loudness to the target (default -14 LUFS, what
//      Spotify / YouTube / Apple Music normalise to) with peaks under the ceiling (-1 dBTP)
//
// Loudness is measured as in ITU-R BS.1770-4 / EBU R128 (K-weighting, 400 ms blocks,
// absolute and relative gates). True peak: 4x oversampling.

#include <juce_audio_basics/juce_audio_basics.h>

namespace gsp::studio
{

struct MasterSettings
{
    double targetLufs = -14.0;
    double ceilingDbtp = -1.0;
    double maxLimitingDb = 8.0; // never squash more than this: a very dynamic mix ends a bit quieter
};

struct MasterReport
{
    double inputLufs = -100.0, outputLufs = -100.0;
    double inputTruePeakDb = -100.0, outputTruePeakDb = -100.0;
    double compressionDb = 0.0;  // largest reduction of the glue compressor
    double limitingDb = 0.0;     // largest reduction of the limiter
    bool reachedTarget = false;  // false: the mix is too dynamic to reach the target within maxLimitingDb
};

// Integrated loudness in LUFS (-100 for silence). Channels 0 and 1 (mono: one channel).
double measureLufs (const juce::AudioBuffer<float>& buffer, double sampleRate);
// Highest true peak in dBTP (4x oversampled).
double measureTruePeakDb (const juce::AudioBuffer<float>& buffer, double sampleRate);

// Masters `buffer` in place. Returns false (buffer untouched) for silence.
bool masterMix (juce::AudioBuffer<float>& buffer, double sampleRate, const MasterSettings& settings, MasterReport& report);

} // namespace gsp::studio
