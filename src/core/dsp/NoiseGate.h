#pragma once

// Noise reduction in the style of high-end profiling amps: instead of an on/off gate it is
// a smooth downward expander. While you play (level above the threshold) nothing is
// touched; when the level falls under it, the gain goes down gradually - the further under,
// the stronger (each dB below takes 4 dB more off), so the hiss in the pauses disappears
// while a note's tail fades naturally instead of being chopped.
//
// - The detector follows the RMS level (not single peaks), so random spikes in the hiss
//   don't open it, and its slow release has no ripple on low notes (no chattering).
// - A 150 ms hold before the expansion starts keeps sustain and quick pauses intact.
// - Opening is near-instant (0.5 ms), so the pick attack is never cut.
// Detection runs on the dry guitar before the amp/capture, where the signal-to-noise
// ratio is best.

#include <algorithm>
#include <cmath>

namespace gsp
{

class NoiseGate
{
public:
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        msSmooth = coeff (5.0);    // RMS over ~5 ms
        msRelease = coeff (50.0);  // the level rises at once and falls smoothly (no ripple)
        gainUp = coeff (0.5);
        gainDown = coeff (60.0);
        holdSamples = (int) (0.150 * fs);
        reset();
    }

    void setThresholdDb (float db) noexcept { thresholdSq = std::pow (10.0f, db / 10.0f); }
    void setEnabled (bool e) noexcept
    {
        if (e && ! enabled)
            reset(); // switching it on never cuts the note being played
        enabled = e;
    }

    void reset() noexcept { power = meanSquare = 0.0f; gain = 1.0f; holdCounter = holdSamples; }

    void process (float* data, int n) noexcept
    {
        if (! enabled)
            return;

        for (int i = 0; i < n; ++i)
        {
            const float x2 = data[i] * data[i];
            power += msSmooth * (x2 - power);
            meanSquare = power > meanSquare ? power : meanSquare + msRelease * (power - meanSquare);

            float target = 1.0f;
            if (meanSquare >= thresholdSq)
            {
                holdCounter = holdSamples;
            }
            else if (holdCounter > 0)
            {
                --holdCounter;
            }
            else
            {
                // amplitude ratio under the threshold r = sqrt(ms / thr); gain = r^4
                const float r2 = meanSquare / thresholdSq;
                target = std::max (floorGain, r2 * r2);
            }

            gain += (target > gain ? gainUp : gainDown) * (target - gain);
            data[i] *= gain;
        }
    }

    // true while the guitar is let through at (almost) full level
    bool isOpen() const noexcept { return gain > 0.5f; }

private:
    float coeff (double ms) const noexcept { return 1.0f - (float) std::exp (-1.0 / (ms * 0.001 * fs)); }

    static constexpr float floorGain = 1.0e-4f; // -80 dB: silence in the pauses
    double fs = 48000.0;
    bool enabled = true;
    float thresholdSq = 1.0e-6f;
    float meanSquare = 0.0f, gain = 1.0f, gainUp = 0.04f, gainDown = 0.0004f;
    float power = 0.0f, msSmooth = 0.004f, msRelease = 0.0004f;
    int holdSamples = 0, holdCounter = 0;
};

} // namespace gsp
