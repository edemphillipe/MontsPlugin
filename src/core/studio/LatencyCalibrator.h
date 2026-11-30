#pragma once

// Measures the real round trip of the audio interface (output -> cable -> input) so that
// recordings line up with what was heard, whatever the driver reports.
//
// While running, the calibrator replaces the app's output with a few short clicks and
// records the input. analyse() finds each click in the recording by cross-correlation
// and returns the delay in samples (median of the clicks; it fails if they disagree,
// if the signal is too weak or if it clips).
//
// Threads: start()/analyse() on the UI thread, process() on the audio thread.

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <vector>

namespace gsp::studio
{

class LatencyCalibrator
{
public:
    static constexpr int numClicks = 8;
    static constexpr double clickSpacingSeconds = 0.35;   // longest latency it can measure
    static constexpr double clickSeconds = 0.003;

    void prepare (double sampleRate);              // UI thread, audio stopped or not running
    void start();                                  // UI thread
    void cancel() { running.store (false); }
    bool isRunning() const noexcept { return running.load(); }
    bool isFinished() const noexcept { return finished.load(); }

    // audio thread: writes the test signal to `out` (mono) and records `in`
    void process (const float* in, float* out, int n) noexcept;

    struct Result
    {
        bool ok = false;
        int samples = 0;          // round trip
        double milliseconds = 0.0;
        int spread = 0;           // max difference between clicks (samples)
        float peak = 0.0f;        // level of the recorded clicks
        juce::String error;
    };
    Result analyse() const;       // UI thread, after isFinished()

private:
    double rate = 48000.0;
    int spacing = 0, clickLength = 0, total = 0;
    std::vector<float> click, recorded;
    std::atomic<bool> running { false }, finished { false };
    int position = 0;             // audio thread
};

} // namespace gsp::studio
