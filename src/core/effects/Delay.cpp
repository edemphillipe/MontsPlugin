#include "effects/Delay.h"

namespace gsp::fx
{
namespace
{
constexpr double maxDelaySeconds = 2.5;
constexpr double pi = 3.14159265358979;

// feedback path coloration per voicing
inline float colour (float x, OnePole& lp, OnePole& hp, int mode) noexcept
{
    x = hp.hp (lp.lp (x));
    if (mode == Delay::Analog) x = std::tanh (1.2f * x) / 1.2f;
    if (mode == Delay::Tape)   x = std::tanh (1.6f * x) / 1.6f;
    if (mode == Delay::Dual)   x = std::tanh (1.05f * x) / 1.05f; // only tames very hot repeats
    return x;
}
}

const std::vector<std::string>& Delay::modeNames()
{
    static const std::vector<std::string> names { "Digital", "Analog", "Tape", "Reverse", "Ping Pong", "Modulado", "Dual" };
    return names;
}

Delay::Delay() : Effect ("delay", "Delay", Placement::PostAmp)
{
    const float lastDivision = (float) subdivisionNames().size() - 1;
    // order matters for the editor layout: selectors are shown in pairs, then the knobs
    pMode      = addParam ({ "mode", "MODO", 0.0f, 6.0f, 0.0f, "", modeNames() });
    pSync      = addParam ({ "sync", "SYNC", 0.0f, 1.0f, 0.0f, "", { "Livre", "TAP" } });
    pDivision  = addParam ({ "division", "DIVISAO", 0.0f, lastDivision, 2.0f, "", subdivisionNames() });
    pDivision2 = addParam ({ "division2", "DIVISAO 2 (DUAL)", 0.0f, lastDivision, 0.0f, "", subdivisionNames() });
    pConfig    = addParam ({ "config", "DUAL: LIGACAO", 0.0f, 1.0f, 0.0f, "", { "Paralelo", "Serie" } });
    pStereo    = addParam ({ "stereo", "DUAL: ESTEREO", 0.0f, 1.0f, 1.0f, "", { "L / R", "Ping-pong" } });
    pTime      = addParam ({ "time", "TIME", 20.0f, 2000.0f, 400.0f, "ms", {}, true });
    pTime2     = addParam ({ "time2", "TIME 2", 20.0f, 2000.0f, 300.0f, "ms", {}, true });
    pFeedback  = addParam ({ "feedback", "REPEATS", 0.0f, 1.0f, 0.35f, "" });
    pMix       = addParam ({ "mix", "MIX", 0.0f, 1.0f, 0.3f, "" });
    pTone      = addParam ({ "tone", "TONE", 0.0f, 1.0f, 0.6f, "" });
    pMod       = addParam ({ "mod", "MOD", 0.0f, 1.0f, 0.2f, "" });
    pWidth     = addParam ({ "width", "WIDTH", 0.0f, 1.0f, 0.6f, "" });
}

double Delay::targetSeconds (int voice) const noexcept
{
    if (choice (pSync) == 1 && tempo != nullptr)
        return std::min (maxDelaySeconds, tempo->secondsFor (choice (voice == 0 ? pDivision : pDivision2)));
    return get (voice == 0 ? pTime : pTime2) * 0.001;
}

void Delay::prepareEffect (double sampleRate, int)
{
    // Reverse reads back up to 2x the segment length.
    const int capacity = (int) (sampleRate * maxDelaySeconds * 2.0) + 4096;
    lineL.prepare (capacity);
    lineR.prepare (capacity);
    line2L.prepare ((int) (sampleRate * maxDelaySeconds) + 4096);
    line2R.prepare ((int) (sampleRate * maxDelaySeconds) + 4096);
    timeSmooth.prepare (sampleRate, 120.0, (float) (targetSeconds (0) * sampleRate));
    timeSmooth2.prepare (sampleRate, 120.0, (float) (targetSeconds (1) * sampleRate));
    // left and right wobble out of step, so the repeats move across the stereo field
    wowL.setRate (sampleRate, 0.55);     wowR.setRate (sampleRate, 0.61);
    flutterL.setRate (sampleRate, 6.3);  flutterR.setRate (sampleRate, 5.9);
    wowR.phase = 0.3; flutterR.phase = 0.6;
    modR.phase = 0.25;  // quadrature: chorus-like width on the Modulated voice
    mod2L.phase = 0.5; mod2R.phase = 0.75;
    lastMode = -1;
}

void Delay::resetEffect()
{
    lineL.clear(); lineR.clear(); line2L.clear(); line2R.clear();
    for (auto* f : { &lpL, &lpR, &hpL, &hpR, &lp2L, &lp2R, &hp2L, &hp2R })
        f->reset();
    reversePhase = 0.0;
    timeSmooth.current = (float) (targetSeconds (0) * fs);
    timeSmooth2.current = (float) (targetSeconds (1) * fs);
}

float Delay::reverseRead (const DelayLine& line, float segment) noexcept
{
    // Two readers, half a segment apart, each sweeping backwards through the last segment,
    // cross-faded with sin^2 windows (sum = 1).
    float out = 0.0f;
    for (int k = 0; k < 2; ++k)
    {
        double p = reversePhase + 0.5 * k;
        p -= std::floor (p);
        const float d = 2.0f + 2.0f * (float) p * segment;
        const float w = (float) std::sin (pi * p);
        out += line.read (d) * w * w;
    }
    return out;
}

void Delay::setFilters (int mode) noexcept
{
    // tone: darker for analog/tape by design
    double cutoff = 1500.0 * std::pow (10.0, (double) get (pTone));       // 1.5 k .. 15 k
    if (mode == Analog) cutoff *= 0.45;
    if (mode == Tape) cutoff *= 0.6;
    const double low = mode == Tape ? 90.0 : (mode == Dual ? 60.0 : 40.0);
    lpL.setLowpass (fs, cutoff);
    hpL.setLowpass (fs, low);
    for (auto* f : { &lpR, &lp2L, &lp2R }) f->a = lpL.a;
    for (auto* f : { &hpR, &hp2L, &hp2R }) f->a = hpL.a;
}

void Delay::processEffect (float* l, float* r, int n, bool inputMuted) noexcept
{
    const int mode = choice (pMode);
    if (mode != lastMode)
    {
        if (lastMode >= 0)
        {
            // a new voicing starts clean (no burst of the old repeats on the other side)
            lineL.clear(); lineR.clear(); line2L.clear(); line2R.clear();
        }
        lastMode = mode;
    }

    setFilters (mode);
    const float mod = get (pMod);
    modL.setRate (fs, 0.4 + 1.6 * mod);
    modR.inc = modL.inc;

    if (mode == Dual)
    {
        processDual (l, r, n, inputMuted);
        return;
    }

    const float target = (float) (targetSeconds (0) * fs);
    const float feedback = std::min (0.98f, get (pFeedback) * (mode == Analog || mode == Tape ? 1.05f : 1.0f));
    const float mix = get (pMix);
    // WIDTH: the right side repeats up to 20 ms later (and wobbles out of step) -> wide image
    const float widthSamples = get (pWidth) * 0.02f * (float) fs;

    const float segment = target; // reverse segment length
    const double reverseInc = 1.0 / std::max (64.0f, segment);

    for (int i = 0; i < n; ++i)
    {
        const float inL = inputMuted ? 0.0f : l[i];
        const float inR = inputMuted ? 0.0f : r[i];
        const float t = timeSmooth.next (target);

        // modulation (in samples), left and right out of phase
        float mL = 0.0f, mR = 0.0f;
        if (mode == Tape)
        {
            const float depth = (float) fs * (0.3f + mod);
            mL = (0.0025f * wowL.sine() + 0.0006f * flutterL.sine()) * depth;
            mR = (0.0025f * wowR.sine() + 0.0006f * flutterR.sine()) * depth;
        }
        else if (mode == Modulated || mode == Analog)
        {
            const float depth = (mode == Modulated ? 0.004f : 0.0008f) * (float) fs * mod;
            mL = modL.sine() * depth;
            mR = modR.sine() * depth;
        }

        float wetL = 0.0f, wetR = 0.0f;
        if (mode == Reverse)
        {
            wetL = reverseRead (lineL, segment);
            wetR = reverseRead (lineR, segment + widthSamples * 0.5f);
            reversePhase += reverseInc;
            if (reversePhase >= 1.0) reversePhase -= 1.0;
        }
        else
        {
            wetL = lineL.read (std::max (2.0f, t + mL));
            wetR = lineR.read (std::max (2.0f, t + mR + (mode == PingPong ? 0.0f : widthSamples)));
        }

        const float fbL = colour (wetL, lpL, hpL, mode);
        const float fbR = colour (wetR, lpR, hpR, mode);

        if (mode == PingPong)
        {
            // mono input enters the left line; repeats bounce L -> R -> L
            lineL.push ((inL + inR) * 0.5f + feedback * fbR);
            lineR.push (feedback * fbL);
        }
        else
        {
            lineL.push (inL + feedback * fbL);
            lineR.push (inR + feedback * fbR);
        }

        if (inputMuted)
        {
            // bypassed: dry passes untouched, the repeats ring out on top
            l[i] += mix * fbL;
            r[i] += mix * fbR;
        }
        else
        {
            // dry stays at unity up to mix = 0.5, then trims slightly
            const float dryGain = 1.0f - std::max (0.0f, mix - 0.5f);
            l[i] = inL * dryGain + mix * fbL;
            r[i] = inR * dryGain + mix * fbR;
        }
    }
}

void Delay::processDual (float* l, float* r, int n, bool inputMuted) noexcept
{
    const float target1 = (float) (targetSeconds (0) * fs);
    const float target2 = (float) (targetSeconds (1) * fs);
    const float feedback = std::min (0.97f, get (pFeedback));
    const float mix = get (pMix), mod = get (pMod);
    const bool series = choice (pConfig) == Series;
    const bool pingPong = choice (pStereo) == DualPingPong;
    // gentle, slow movement (a clean digital delay with a touch of life)
    const float depth = 0.0006f * (float) fs * mod;
    mod2L.inc = mod2R.inc = modL.inc * 0.83;
    constexpr float voiceGain = 0.85f; // two delays: a bit less each, same overall level

    for (int i = 0; i < n; ++i)
    {
        const float inL = inputMuted ? 0.0f : l[i];
        const float inR = inputMuted ? 0.0f : r[i];
        const float mono = 0.5f * (inL + inR);
        const float t1 = timeSmooth.next (target1), t2 = timeSmooth2.next (target2);

        // delay 1 = lineL/lineR, delay 2 = line2L/line2R (each side is a delay line)
        const float a1 = colour (lineL.read (std::max (2.0f, t1 + depth * modL.sine())), lpL, hpL, Dual);
        const float b1 = colour (lineR.read (std::max (2.0f, t1 + depth * modR.sine())), lpR, hpR, Dual);
        const float a2 = colour (line2L.read (std::max (2.0f, t2 + depth * mod2L.sine())), lp2L, hp2L, Dual);
        const float b2 = colour (line2R.read (std::max (2.0f, t2 + depth * mod2R.sine())), lp2R, hp2R, Dual);

        // series: delay 2 repeats what delay 1 plays; parallel: both hear the guitar
        const float in1 = mono;
        const float in2 = series ? (a1 + b1) : mono;

        float wetL, wetR;
        if (pingPong)
        {
            // every repeat changes side, at each delay's own subdivision:
            // delay 1 starts on the left, delay 2 on the right
            lineL.push (in1 + feedback * b1);
            lineR.push (feedback * a1);
            line2R.push (in2 + feedback * a2);
            line2L.push (feedback * b2);
            wetL = a1 + a2;
            wetR = b1 + b2;
        }
        else
        {
            // delay 1 only on the left, delay 2 only on the right
            lineL.push (in1 + feedback * a1);
            lineR.push (0.0f);
            line2R.push (in2 + feedback * b2);
            line2L.push (0.0f);
            wetL = a1;
            wetR = b2;
        }
        wetL *= voiceGain;
        wetR *= voiceGain;

        if (inputMuted)
        {
            l[i] += mix * wetL;
            r[i] += mix * wetR;
        }
        else
        {
            const float dryGain = 1.0f - std::max (0.0f, mix - 0.5f);
            l[i] = inL * dryGain + mix * wetL;
            r[i] = inR * dryGain + mix * wetR;
        }
    }
}

} // namespace gsp::fx
