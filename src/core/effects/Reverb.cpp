#include "effects/Reverb.h"




namespace gsp::fx
{
namespace
{
// Mutually prime line lengths in ms (spread 30..90 ms at size 1).
constexpr float lineMs[8] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 61.7f, 71.3f, 83.9f };
constexpr float diffMs[4] = { 4.7f, 3.6f, 12.7f, 9.3f };
// long diffusers for the Cloud family (ms, left; the right side is 9 % longer)
constexpr float cloudMs[4] = { 19.3f, 27.1f, 37.9f, 51.7f };
// allpass inside each tank line (ms at size 1)
constexpr float tankApMs[8] = { 7.3f, 9.1f, 11.3f, 5.9f, 13.7f, 8.3f, 10.1f, 6.7f };
constexpr float maxSize = 2.8f;
// wet level per voicing (measured with a noise burst: the tails sit a few dB under the dry
// guitar at MIX 1, Cloud the fullest)
constexpr float hallGain = 2.25f, plateGain = 2.15f, roomGain = 1.4f, springGain = 1.3f,
                ambientGain = 2.4f, cloudGain = 2.7f, shimmerGain = 2.2f;
}

const std::vector<std::string>& Reverb::modeNames()
{
    static const std::vector<std::string> names { "Hall", "Plate", "Room", "Spring", "Ambient", "Cloud", "Shimmer" };
    return names;
}

Reverb::Reverb() : Effect ("reverb", "Reverb", Placement::PostAmp)
{
    pMode     = addParam ({ "mode", "MODO", 0.0f, 6.0f, 0.0f, "", modeNames() });
    pDecay    = addParam ({ "decay", "DECAY", 0.2f, 20.0f, 2.5f, "s", {}, true });
    pPreDelay = addParam ({ "predelay", "PRE-DELAY", 0.0f, 250.0f, 20.0f, "ms" });
    pTone     = addParam ({ "tone", "TONE", 0.0f, 1.0f, 0.5f, "" });
    pMix      = addParam ({ "mix", "MIX", 0.0f, 1.0f, 0.3f, "" });
    pMod      = addParam ({ "mod", "MOD", 0.0f, 1.0f, 0.4f, "" });
    pParam    = addParam ({ "param", "TEXTURA", 0.0f, 1.0f, 0.5f, "" }); // shimmer amount / spring drip / cloud density
    pHiDamp   = addParam ({ "hidamp", "HI DAMP", 0.0f, 1.0f, 0.5f, "" });   // how fast the highs die out
    pLowDamp  = addParam ({ "lowdamp", "LOW DAMP", 0.0f, 1.0f, 0.4f, "" }); // how fast the lows die out
}

float Reverb::OctaveUp::process (float x) noexcept
{
    line.push (x);
    // Each grain's read pointer moves twice as fast as the write pointer -> one octave up.
    float out = 0.0f;
    for (int k = 0; k < 2; ++k)
    {
        double p = phase + 0.5 * k;
        p -= std::floor (p);
        const float d = 2.0f + window * (1.0f - (float) p);
        const float w = (float) std::sin (3.14159265358979 * p);
        out += line.read (d) * w * w;
    }
    phase += 1.0 / window;
    if (phase >= 1.0) phase -= 1.0;
    return out;
}

void Reverb::prepareEffect (double sampleRate, int)
{
    const float scale = (float) sampleRate / 1000.0f;
    preDelayL.prepare ((int) (0.3 * sampleRate));
    preDelayR.prepare ((int) (0.3 * sampleRate));
    for (int i = 0; i < numCloudDiffusers; ++i)
    {
        const int cap = (int) (cloudMs[i] * 1.09f * 1.25f * scale) + 64;
        cloudL[i].line.prepare (cap);
        cloudR[i].line.prepare (cap);
        cloudLfo[i].setRate (sampleRate, 0.13 + 0.05 * i);
        cloudLfo[i].phase = 0.23 * i;
    }
    for (int i = 0; i < numDiffusers; ++i)
    {
        diffL[i].line.prepare ((int) (diffMs[i] * 2.0f * scale) + 8);
        diffR[i].line.prepare ((int) (diffMs[i] * 2.0f * scale) + 8);
    }
    for (int i = 0; i < numSpringAllpasses; ++i)
        spring[i].line.prepare (16);
    for (int i = 0; i < numLines; ++i)
    {
        baseLen[i] = lineMs[i] * scale;
        lines[i].prepare ((int) (baseLen[i] * maxSize) + 256);
        tankAp[i].line.prepare ((int) (tankApMs[i] * 2.0f * scale) + 64);
        lineLfo[i].setRate (sampleRate, 0.1 + 0.07 * i);
        lineLfo[i].phase = i / (double) numLines;
    }
    shimmerL.line.prepare (8192);
    shimmerR.line.prepare (8192);
    shimmerL.window = shimmerR.window = (float) (0.045 * sampleRate);
    shimmerR.phase = 0.37;
    lastMode = -1;
}

void Reverb::resetEffect()
{
    preDelayL.clear();
    preDelayR.clear();
    for (auto& a : cloudL) a.line.clear();
    for (auto& a : cloudR) a.line.clear();
    for (auto& a : tankAp) a.line.clear();
    for (auto& a : diffL) a.line.clear();
    for (auto& a : diffR) a.line.clear();
    for (auto& a : spring) a.line.clear();
    for (int i = 0; i < numLines; ++i) { lines[i].clear(); damp[i].reset(); lowCut[i].reset(); state[i] = 0.0f; }
    tiltL.reset();
    tiltR.reset();
    shimmerL.line.clear(); shimmerR.line.clear();
    shimmerFbL = shimmerFbR = 0.0f;
}

void Reverb::configure (int mode) noexcept
{
    earlyGain = 0.0f;
    cloudDiffusion = 0.0f;
    switch (mode)
    {
        case Hall:    sizeScale = 1.6f; diffusion = 0.70f; modDepth = 10.0f; highDamp = 7000.0f; lowDampHz = 50.0f; decayScale = 1.0f;
                      tankDiffusion = 0.35f; wetGain = hallGain; break;
        case Plate:   sizeScale = 0.9f; diffusion = 0.78f; modDepth = 4.0f;  highDamp = 11000.0f; lowDampHz = 120.0f; decayScale = 1.0f;
                      tankDiffusion = 0.5f; wetGain = plateGain; break;
        case Room:    sizeScale = 0.5f; diffusion = 0.60f; modDepth = 2.0f;  highDamp = 6000.0f; lowDampHz = 80.0f; decayScale = 0.5f; earlyGain = 0.4f;
                      tankDiffusion = 0.3f; wetGain = roomGain; break;
        case Spring:  sizeScale = 0.45f; diffusion = 0.50f; modDepth = 1.0f; highDamp = 4500.0f; lowDampHz = 200.0f; decayScale = 0.8f;
                      tankDiffusion = 0.0f; wetGain = springGain; break;
        case Ambient: sizeScale = 2.2f; diffusion = 0.75f; modDepth = 14.0f; highDamp = 5000.0f; lowDampHz = 80.0f; decayScale = 1.2f;
                      tankDiffusion = 0.55f; cloudDiffusion = 0.55f; wetGain = ambientGain; break;
        // Cloud: huge, slow-building, very dense and gently chorused wash
        case Cloud:   sizeScale = 2.8f; diffusion = 0.80f; modDepth = 26.0f; highDamp = 6500.0f; lowDampHz = 60.0f; decayScale = 1.4f;
                      tankDiffusion = 0.62f; cloudDiffusion = 0.7f; wetGain = cloudGain; break;
        case Shimmer: sizeScale = 2.4f; diffusion = 0.80f; modDepth = 12.0f; highDamp = 8000.0f; lowDampHz = 150.0f; decayScale = 1.3f;
                      tankDiffusion = 0.55f; cloudDiffusion = 0.5f; wetGain = shimmerGain; break;
        default: break;
    }

    const float scale = (float) fs / 1000.0f;
    for (int i = 0; i < numDiffusers; ++i)
    {
        diffL[i].delay = diffMs[i] * scale * std::min (sizeScale, 1.5f);
        diffR[i].delay = diffMs[i] * scale * std::min (sizeScale, 1.5f) * 1.07f;
        diffL[i].g = diffR[i].g = diffusion;
    }
    for (int i = 0; i < numCloudDiffusers; ++i)
    {
        cloudL[i].delay = cloudMs[i] * scale;
        cloudR[i].delay = cloudMs[i] * scale * 1.09f;
    }
    for (int i = 0; i < numLines; ++i)
    {
        tankAp[i].delay = tankApMs[i] * scale * std::min (sizeScale, 2.0f);
        tankAp[i].g = tankDiffusion;
    }
    for (int i = 0; i < numSpringAllpasses; ++i)
    {
        spring[i].delay = 1.0f + (float) (i % 3);
        spring[i].g = 0.62f; // dispersive chain -> the "boing" chirp
    }
    for (int i = 0; i < numLines; ++i)
    {
        lineLen[i] = std::min (baseLen[i] * sizeScale, (float) lines[i].capacity() - modDepth * 4.0f - 8.0f);
    }
}

void Reverb::processEffect (float* l, float* r, int n, bool inputMuted) noexcept
{
    const int mode = choice (pMode);
    if (mode != lastMode)
    {
        configure (mode);
        if (lastMode >= 0)
            resetEffect(); // avoid a burst when the voicing changes
        lastMode = mode;
    }

    const float t60 = get (pDecay) * decayScale;
    const float tone = get (pTone);
    const float hiDamp = get (pHiDamp), lowDamp = get (pLowDamp);
    // HI DAMP: in-loop low-pass around the mode's own value (x2.8 brighter .. x0.35 darker)
    const double hiCut = std::min (0.45 * fs, (double) highDamp * std::pow (2.0, 3.0 * (0.5 - hiDamp)));
    // LOW DAMP: how much of the low end is taken out on every pass, and up to which frequency
    const float lowAmount = 0.15f + 0.8f * lowDamp;
    const double lowCutHz = lowDampHz * (1.0 + 5.0 * lowDamp);
    // TONE: tilt around 1 kHz on the reverb sound, -8..+10 dB highs / +4..-4 dB lows
    const float tilt = 2.0f * (tone - 0.5f);
    const float highGain = std::pow (10.0f, (tilt >= 0.0f ? 10.0f : 8.0f) * tilt / 20.0f);
    const float lowGain = std::pow (10.0f, -4.0f * tilt / 20.0f);
    tiltL.setLowpass (fs, 1000.0);
    tiltR.setLowpass (fs, 1000.0);
    const float mix = get (pMix);
    const float modAmt = get (pMod) * modDepth * (float) fs / 48000.0f;
    const float param = get (pParam);
    const float pre = get (pPreDelay) * 0.001f * (float) fs;

    float gains[numLines];
    for (int i = 0; i < numLines; ++i)
    {
        // the in-loop allpass adds its own delay to the loop (on average)
        const float loop = lineLen[i] + (tankDiffusion > 0.0f ? tankAp[i].delay : 0.0f);
        gains[i] = std::pow (10.0f, -3.0f * (loop / (float) fs) / std::max (0.05f, t60));
        damp[i].setLowpass (fs, hiCut);
        lowCut[i].setLowpass (fs, lowCutHz);
    }
    shimmerLp.setLowpass (fs, 7000.0);
    const float shimmerAmount = mode == Shimmer ? 0.55f * param : 0.0f;
    if (mode == Spring)
        for (auto& a : spring) a.g = 0.5f + 0.25f * param;
    // TEXTURA in Cloud / Ambient: density of the long diffusers (thin .. very thick)
    const float cloudG = cloudDiffusion > 0.0f
                           ? juce::jlimit (0.0f, 0.8f, cloudDiffusion + (mode == Shimmer ? 0.0f : 0.25f * (param - 0.5f)))
                           : 0.0f;
    for (int d = 0; d < numCloudDiffusers; ++d)
        cloudL[d].g = cloudR[d].g = cloudG;
    const float cloudMod = modAmt * 0.5f;
    const float tankMod = modAmt * 0.25f;

    for (int s = 0; s < n; ++s)
    {
        float inL = inputMuted ? 0.0f : l[s];
        float inR = inputMuted ? 0.0f : r[s];

        // true stereo: each side has its own pre-delay and diffusion
        preDelayL.push (inL);
        preDelayR.push (inR);
        float xl = (pre >= 1.0f ? preDelayL.read (pre) : inL) + shimmerFbL;
        float xr = (pre >= 1.0f ? preDelayR.read (pre) : inR) + shimmerFbR;

        if (mode == Spring)
            for (auto& a : spring) { xl = a.process (xl); }

        for (int d = 0; d < numDiffusers; ++d)
        {
            xl = diffL[d].process (xl);
            xr = diffR[d].process (xr);
        }
        if (mode == Spring)
            xr = xl;

        if (cloudG > 0.0f)
            for (int d = 0; d < numCloudDiffusers; ++d)
            {
                const float m = cloudMod * cloudLfo[d].sine();
                xl = cloudL[d].process (xl, cloudL[d].delay + m + cloudMod + 1.0f);
                xr = cloudR[d].process (xr, cloudR[d].delay - m + cloudMod + 1.0f);
            }

        // read the network
        float out[numLines];
        for (int i = 0; i < numLines; ++i)
        {
            const float lfo = lineLfo[i].sine();
            out[i] = lines[i].read (lineLen[i] + modAmt * lfo + modAmt + 1.0f);
            if (tankDiffusion > 0.0f)
                out[i] = tankAp[i].process (out[i], tankAp[i].delay - tankMod * lfo + tankMod + 1.0f);
        }

        // Householder feedback matrix: y = x - (2/N) * sum(x)
        float sum = 0.0f;
        for (int i = 0; i < numLines; ++i) sum += out[i];
        const float k = 2.0f / numLines * sum;

        for (int i = 0; i < numLines; ++i)
        {
            float v = out[i] - k;
            v = damp[i].lp (v);
            v = v - lowCut[i].lp (v) * lowAmount;          // low-frequency damping
            const float input = (i % 2 == 0) ? xl : xr;
            lines[i].push (input * 0.6f + v * gains[i]);
        }

        // stereo taps: the left input feeds the even lines and the right input the odd ones;
        // the two sums are uncorrelated (wide, and still solid when summed to mono)
        float wetL = out[0] + out[2] + out[4] + out[6];
        float wetR = out[1] + out[3] + out[5] + out[7];
        wetL *= 0.35f * wetGain;
        wetR *= 0.35f * wetGain;

        if (earlyGain > 0.0f)
        {
            wetL += earlyGain * xl * 0.5f;
            wetR += earlyGain * xr * 0.5f;
        }

        if (shimmerAmount > 0.0f)
        {
            // soft-limited so a long decay can never run away
            shimmerFbL = std::tanh (shimmerLp.lp (shimmerL.process (wetL)) * shimmerAmount);
            shimmerFbR = std::tanh (shimmerR.process (wetR) * shimmerAmount);
        }
        else
        {
            shimmerFbL = shimmerFbR = 0.0f;
        }

        // TONE on what you hear (the shimmer loop above uses the untilted sound, so it stays stable)
        const float lowL = tiltL.lp (wetL), lowR = tiltR.lp (wetR);
        wetL = lowL * lowGain + (wetL - lowL) * highGain;
        wetR = lowR * lowGain + (wetR - lowR) * highGain;

        if (inputMuted)
        {
            l[s] += mix * wetL;
            r[s] += mix * wetR;
        }
        else
        {
            const float dryGain = 1.0f - std::max (0.0f, mix - 0.5f);
            l[s] = inL * dryGain + mix * wetL;
            r[s] = inR * dryGain + mix * wetR;
        }
    }
}

} // namespace gsp::fx
