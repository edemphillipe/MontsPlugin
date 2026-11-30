// Phase 2 tests: pedals, delay timing and tempo sync, reverb decay, stability, aliasing,
// bypass, pedal order and presets, CPU budget.

#include "TestUtil.h"

#include "effects/Delay.h"
#include "effects/Drives.h"
#include "effects/Modulation.h"
#include "effects/Reverb.h"
#include "engine/Pedalboard.h"

#include <juce_dsp/juce_dsp.h>

#include <chrono>

using namespace gsptest;
using gsp::fx::Effect;

namespace
{
constexpr double fs = 48000.0;
constexpr int block = 128;

struct Stereo
{
    std::vector<float> l, r;
};

Stereo run (Effect& fx, const std::vector<float>& in, int blockSize = block)
{
    Stereo out { in, in };
    for (size_t s = 0; s < in.size(); s += (size_t) blockSize)
    {
        const int n = (int) std::min ((size_t) blockSize, in.size() - s);
        fx.process (out.l.data() + s, out.r.data() + s, n);
    }
    return out;
}

std::vector<float> impulse (int length, int at = 0)
{
    std::vector<float> x ((size_t) length, 0.0f);
    x[(size_t) at] = 1.0f;
    return x;
}

std::vector<float> sine (int length, double hz, float amp)
{
    std::vector<float> x ((size_t) length);
    for (int i = 0; i < length; ++i)
        x[(size_t) i] = amp * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / fs);
    return x;
}

float peak (const std::vector<float>& v, size_t from = 0, size_t to = 0)
{
    if (to == 0 || to > v.size()) to = v.size();
    float p = 0;
    for (size_t i = from; i < to; ++i) p = std::max (p, std::abs (v[i]));
    return p;
}

size_t argmaxAbs (const std::vector<float>& v, size_t from, size_t to)
{
    size_t best = from;
    for (size_t i = from; i < std::min (to, v.size()); ++i)
        if (std::abs (v[i]) > std::abs (v[best])) best = i;
    return best;
}

// Harmonic-distortion proxy: energy left after removing the best-fit fundamental.
double residualRatioDb (const std::vector<float>& y, double hz, size_t from)
{
    double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0, mean = 0;
    for (size_t i = from; i < y.size(); ++i) mean += y[i];
    mean /= (double) (y.size() - from);
    for (size_t i = from; i < y.size(); ++i)
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * hz * (double) i / fs;
        const double s = std::sin (w), c = std::cos (w), v = y[i] - mean;
        ss += s * s; cc += c * c; sc += s * c; ys += v * s; yc += v * c;
    }
    const double det = ss * cc - sc * sc;
    const double A = (ys * cc - yc * sc) / det, B = (yc * ss - ys * sc) / det;
    double e = 0, f = 0;
    for (size_t i = from; i < y.size(); ++i)
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * hz * (double) i / fs;
        const double fit = A * std::sin (w) + B * std::cos (w);
        e += (y[i] - mean - fit) * (y[i] - mean - fit);
        f += fit * fit;
    }
    return 10.0 * std::log10 (std::max (e, 1e-30) / std::max (f, 1e-30));
}

// Energy at non-harmonic frequencies (aliasing) relative to total, via FFT.
double aliasRatioDb (const std::vector<float>& y, double hz, size_t from)
{
    const int order = 15, size = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) size * 2, 0.0f);
    for (int i = 0; i < size; ++i)
    {
        const float w = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi * i / (size - 1));
        buf[(size_t) i] = y[from + (size_t) i] * w;
    }
    fft.performFrequencyOnlyForwardTransform (buf.data());
    double harmonic = 0, alias = 0;
    for (int k = 2; k < size / 2; ++k)
    {
        const double f = k * fs / size;
        const double ratio = f / hz;
        const double dist = std::abs (ratio - std::round (ratio)) * hz; // Hz from nearest harmonic
        const double e = (double) buf[(size_t) k] * buf[(size_t) k];
        if (f < 20.0) continue;
        (dist < 30.0 ? harmonic : alias) += e;
    }
    return 10.0 * std::log10 (std::max (alias, 1e-30) / std::max (harmonic, 1e-30));
}

// Schroeder backward integration; returns T60 extrapolated from the -5..-25 dB range.
double measureT60 (const std::vector<float>& l, const std::vector<float>& r, size_t from)
{
    std::vector<double> e (l.size() - from);
    double acc = 0;
    for (size_t i = l.size(); i-- > from;)
    {
        acc += (double) l[i] * l[i] + (double) r[i] * r[i];
        e[i - from] = acc;
    }
    const double total = e[0];
    int t5 = -1, t25 = -1;
    for (size_t i = 0; i < e.size(); ++i)
    {
        const double db = 10.0 * std::log10 (e[i] / total);
        if (t5 < 0 && db <= -5.0) t5 = (int) i;
        if (t25 < 0 && db <= -25.0) { t25 = (int) i; break; }
    }
    if (t5 < 0 || t25 < 0) return -1.0;
    return (t25 - t5) / fs * 3.0; // 20 dB span -> 60 dB
}

template <typename T>
std::unique_ptr<T> make()
{
    auto p = std::make_unique<T>();
    p->prepare (fs, block);
    return p;
}

// --------------------------------------------------------------------------------------------
void testAllPedalsStable()
{
    gsp::Pedalboard board;
    board.prepare (fs, block);
    const auto in = guitarLikeSignal ((int) fs * 2, fs);

    for (int i = 0; i < board.size(); ++i)
    {
        auto& fx = board.pedal (i);
        // every selectable mode of every selector
        int modeParam = fx.indexOf ("mode");
        const int modes = modeParam >= 0 ? (int) fx.getParams()[(size_t) modeParam].choices.size() : 1;
        for (int m = 0; m < modes; ++m)
        {
            if (modeParam >= 0) fx.set (modeParam, (float) m);
            fx.enabled = true;
            fx.prepare (fs, block);
            const auto out = run (fx, in);
            const float pk = std::max (peak (out.l), peak (out.r));
            const std::string label = fx.getName() + (modeParam >= 0 ? " / " + fx.getParams()[(size_t) modeParam].choices[(size_t) m] : "");
            CHECK (allFinite (out.l) && allFinite (out.r), "%s: NaN/Inf", label.c_str());
            CHECK (rms (out.l) > 1e-3, "%s: silent", label.c_str());
            CHECK (pk < 4.0f, "%s: peak %.2f", label.c_str(), pk);
        }
        if (modeParam >= 0) fx.set (modeParam, 0.0f);
    }
    std::printf ("  %d pedals, every mode: finite, audible, bounded\n", board.size());
}

void testBypassIsTransparent()
{
    gsp::Pedalboard board;
    board.prepare (fs, block);
    const auto in = guitarLikeSignal ((int) fs, fs);
    for (int i = 0; i < board.size(); ++i)
    {
        auto& fx = board.pedal (i);
        fx.enabled = false;
        fx.prepare (fs, block);
        const auto out = run (fx, in);
        CHECK (maxAbsDiff (out.l, in) < 1e-7f && maxAbsDiff (out.r, in) < 1e-7f,
               "%s bypassed changes the signal", fx.getName().c_str());
    }
}

void testSwitchingIsClickFree()
{
    // Toggle a heavy pedal on and off repeatedly on a quiet sine; the 20 ms crossfade must keep
    // the sample-to-sample step close to what the signal itself has.
    auto fuzz = make<gsp::fx::Fuzz>();
    fuzz->enabled = false;
    auto in = sine ((int) fs, 220.0, 0.1f);
    Stereo out { in, in };
    for (size_t s = 0; s < in.size(); s += block)
    {
        if ((s / block) % 40 == 20) fuzz->enabled = ! fuzz->enabled.load();
        fuzz->process (out.l.data() + s, out.r.data() + s, block);
    }
    auto maxStepOf = [] (const std::vector<float>& v)
    {
        float m = 0;
        for (size_t i = 1; i < v.size(); ++i) m = std::max (m, std::abs (v[i] - v[i - 1]));
        return m;
    };
    // reference: the fuzz's own square-ish edges with the pedal simply left on
    auto steady = make<gsp::fx::Fuzz>();
    steady->enabled = true;
    const auto on = run (*steady, in);
    const float toggling = maxStepOf (out.l), reference = maxStepOf (on.l);
    std::printf ("  largest step: %.3f while toggling vs %.3f with the pedal left on\n", toggling, reference);
    CHECK (toggling <= reference * 1.1f + 0.01f, "click when toggling (%.3f vs %.3f)", toggling, reference);
}

void testDelayTiming()
{
    auto d = make<gsp::fx::Delay>();
    d->enabled = true;
    d->set ("mix", 1.0f);
    d->set ("feedback", 0.0f);
    d->set ("width", 0.0f);
    d->set ("tone", 1.0f);
    d->set ("mod", 0.0f);
    d->set ("time", 250.0f);
    d->reset();
    auto out = run (*d, impulse ((int) fs));
    const size_t hit = argmaxAbs (out.l, 100, out.l.size());
    std::printf ("  free 250 ms -> echo at %zu samples (expected %d)\n", hit, (int) (0.25 * fs));
    CHECK (std::abs ((long) hit - (long) (0.25 * fs)) <= 3, "echo at %zu", hit);

    // Tap tempo: 120 BPM, dotted eighth = 0.375 s
    gsp::fx::TempoClock clock;
    clock.bpm = 120.0;
    d->setTempoClock (&clock);
    d->set ("sync", 1.0f);
    d->set ("division", (float) gsp::fx::Subdivision::DottedEighth);
    d->reset();
    out = run (*d, impulse ((int) fs));
    const size_t hit2 = argmaxAbs (out.l, 100, out.l.size());
    std::printf ("  TAP 120 BPM, 1/8 pontuada -> echo at %zu samples (expected %d)\n", hit2, (int) (0.375 * fs));
    CHECK (std::abs ((long) hit2 - (long) (0.375 * fs)) <= 3, "synced echo at %zu", hit2);
    CHECK (std::abs (d->targetSeconds() - 0.375) < 1e-9, "targetSeconds %f", d->targetSeconds());
}

void testPingPong()
{
    auto d = make<gsp::fx::Delay>();
    d->enabled = true;
    d->set ("mode", (float) gsp::fx::Delay::PingPong);
    d->set ("mix", 1.0f);
    d->set ("feedback", 0.7f);
    d->set ("tone", 1.0f);
    d->set ("mod", 0.0f);
    d->set ("time", 200.0f);
    d->reset();
    const auto out = run (*d, impulse ((int) fs));
    const size_t t = (size_t) (0.2 * fs);
    const float l1 = peak (out.l, t - 50, t + 50), r1 = peak (out.r, t - 50, t + 50);
    const float l2 = peak (out.l, 2 * t - 50, 2 * t + 50), r2 = peak (out.r, 2 * t - 50, 2 * t + 50);
    std::printf ("  echo 1: L=%.3f R=%.3f   echo 2: L=%.3f R=%.3f\n", l1, r1, l2, r2);
    CHECK (l1 > 0.1f && r1 < 0.01f, "first repeat should be left only");
    CHECK (r2 > 0.05f && l2 < 0.01f, "second repeat should be right only");
}

void testReverseDelay()
{
    // A plucked note (sharp attack, slow decay) played backwards swells up and stops abruptly.
    auto d = make<gsp::fx::Delay>();
    d->enabled = true;
    d->set ("mode", (float) gsp::fx::Delay::Reverse);
    d->set ("mix", 1.0f);
    d->set ("feedback", 0.0f);
    d->set ("time", 500.0f);
    d->reset();
    std::vector<float> in ((size_t) (fs * 3), 0.0f);
    for (int i = 0; i < (int) (0.4 * fs); ++i)
        in[(size_t) i] = 0.5f * (float) std::exp (-i / (0.08 * fs)) * (float) std::sin (2 * juce::MathConstants<double>::pi * 330 * i / fs);
    // at mix = 1 the dry gain is 0.5: remove it to keep only the reversed repeats
    auto wet = run (*d, in);
    for (size_t i = 0; i < in.size(); ++i) wet.l[i] -= 0.5f * in[i];
    // energy in the first vs second half of each 250 ms window after the note
    double rising = 0, falling = 0;
    const size_t a = (size_t) (0.5 * fs), b = (size_t) (1.5 * fs);
    std::vector<double> env;
    for (size_t s = a; s < b; s += 480) env.push_back (rms (wet.l, s, s + 480));
    const size_t maxAt = (size_t) std::distance (env.begin(), std::max_element (env.begin(), env.end()));
    for (size_t k = 1; k <= maxAt && k < env.size(); ++k) rising += env[k] > env[k - 1] ? 1 : 0;
    falling = (double) maxAt;
    std::printf ("  reversed note: envelope rises over %zu of %zu frames before its peak\n", (size_t) rising, maxAt);
    CHECK (rms (wet.l, a, b) > 1e-3, "reverse produced nothing");
    CHECK (maxAt >= 5 && rising >= 0.6 * falling, "envelope does not swell (peak at frame %zu)", maxAt);
}

void testReverbDecay()
{
    auto rv = make<gsp::fx::Reverb>();
    rv->enabled = true;
    rv->set ("mix", 1.0f);
    rv->set ("predelay", 0.0f);
    double previous = 0;
    for (float decay : { 1.0f, 2.5f, 6.0f })
    {
        rv->set ("decay", decay);
        rv->reset();
        auto in = impulse ((int) (fs * (decay * 1.5 + 1.0)));
        auto out = run (*rv, in);
        out.l[0] -= 1.0f * 0.5f; out.r[0] -= 1.0f * 0.5f; // remove dry part of the impulse
        const double t60 = measureT60 (out.l, out.r, 0);
        std::printf ("  Hall decay %.1f s -> measured T60 %.2f s\n", decay, t60);
        CHECK (t60 > decay * 0.5 && t60 < decay * 1.6, "T60 %.2f for decay %.1f", t60, decay);
        CHECK (t60 > previous, "decay knob is not monotonic");
        previous = t60;
    }

    // stereo: left and right tails should be decorrelated
    rv->set ("decay", 2.5f);
    rv->reset();
    auto out = run (*rv, impulse ((int) fs * 2));
    double lr = 0, ll = 0, rr = 0;
    for (size_t i = 2000; i < out.l.size(); ++i) { lr += out.l[i] * out.r[i]; ll += out.l[i] * out.l[i]; rr += out.r[i] * out.r[i]; }
    const double corr = lr / std::sqrt (ll * rr);
    std::printf ("  L/R correlation of the tail: %.2f\n", corr);
    CHECK (std::abs (corr) < 0.5, "tail is not stereo (corr %.2f)", corr);
}

void testShimmerStable()
{
    auto rv = make<gsp::fx::Reverb>();
    rv->enabled = true;
    rv->set ("mode", (float) gsp::fx::Reverb::Shimmer);
    rv->set ("decay", 20.0f);
    rv->set ("param", 1.0f);
    rv->set ("mix", 1.0f);
    std::vector<float> in ((size_t) (fs * 14), 0.0f);
    std::mt19937 rng (5);
    std::normal_distribution<float> nd (0.0f, 0.2f);
    for (size_t i = 0; i < (size_t) (fs * 2); ++i) in[i] = nd (rng);
    const auto out = run (*rv, in);
    const float early = peak (out.l, (size_t) (fs * 2), (size_t) (fs * 4));
    const float late = peak (out.l, (size_t) (fs * 12), out.l.size());
    std::printf ("  shimmer, decay 20 s, max amount: peak %.2f after input, %.2f ten seconds later\n", early, late);
    CHECK (allFinite (out.l), "NaN");
    CHECK (late < 2.0f && late <= early * 1.5f, "shimmer runs away (%.2f -> %.2f)", early, late);
}

void testReverbTailWhenBypassed()
{
    auto rv = make<gsp::fx::Reverb>();
    rv->enabled = true;
    rv->set ("decay", 3.0f);
    rv->set ("mix", 0.5f);
    std::vector<float> in ((size_t) fs, 0.0f);
    for (size_t i = 0; i < 4800; ++i) in[i] = 0.5f * (float) std::sin (i * 0.05);
    Stereo out { in, in };
    for (size_t s = 0; s < in.size(); s += block)
    {
        if (s == 9600) rv->enabled = false; // switch off right after the note
        rv->process (out.l.data() + s, out.r.data() + s, block);
    }
    const double tail = rms (out.l, 24000, 48000);
    std::printf ("  tail after switching off: rms %.4f\n", tail);
    CHECK (tail > 1e-3, "reverb tail was cut when the pedal was switched off");
}

void testDrives()
{
    for (const char* type : { "overdrive", "distortion", "fuzz" })
    {
        gsp::Pedalboard board;
        auto& fx = board.pedal (board.indexOfType (type));
        fx.enabled = true;
        const int gainParam = 0;
        fx.prepare (fs, block);

        fx.set (gainParam, 0.05f);
        fx.reset();
        const auto lo = run (fx, sine ((int) fs, 440.0, 0.2f));
        fx.set (gainParam, 0.95f);
        fx.reset();
        const auto hi = run (fx, sine ((int) fs, 440.0, 0.2f));
        const double dLo = residualRatioDb (lo.l, 440.0, 4800), dHi = residualRatioDb (hi.l, 440.0, 4800);

        // aliasing: a 3.7 kHz sine through max gain
        fx.reset();
        const auto al = run (fx, sine ((int) fs, 3700.0, 0.3f));
        const double alias = aliasRatioDb (al.l, 3700.0, 4800);
        std::printf ("  %-10s distortion %.1f dB (low gain) -> %.1f dB (high gain); aliasing %.1f dB\n", type, dLo, dHi, alias);
        CHECK (dHi > dLo + 6.0, "%s: gain knob doesn't add distortion", type);
        CHECK (alias < -30.0, "%s: aliasing %.1f dB", type, alias);
    }
}


// energy of x in a band around f (2nd-order band-pass), dB
double bandDb (const std::vector<float>& x, double f)
{
    // two band-passes in series: steep enough that a loud neighbouring band doesn't leak in
    juce::dsp::IIR::Filter<float> bp, bp2;
    bp.coefficients = juce::dsp::IIR::Coefficients<float>::makeBandPass (fs, f, 1.4);
    bp2.coefficients = juce::dsp::IIR::Coefficients<float>::makeBandPass (fs, f, 1.4);
    double e = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const float y = bp2.processSample (bp.processSample (x[i]));
        if (i > x.size() / 4)
            e += (double) y * y;
    }
    return 10.0 * std::log10 (e / (double) x.size() + 1e-20);
}

void testCrunchToneStack()
{
    auto d = make<gsp::fx::Distortion>();
    d->enabled = true;
    const auto in = gsptest::guitarLikeSignal ((int) fs, fs);
    auto with = [&] (const char* knob, float v)
    {
        for (const char* k : { "bass", "middle", "treble" })
            d->set (k, 0.5f);
        d->set (knob, v);
        d->reset();
        return run (*d, in).l;
    };
    const double bassLo = bandDb (with ("bass", 0.0f), 100.0), bassHi = bandDb (with ("bass", 1.0f), 100.0);
    const double midLo = bandDb (with ("middle", 0.0f), 600.0), midHi = bandDb (with ("middle", 1.0f), 600.0);
    const double trebLo = bandDb (with ("treble", 0.0f), 3000.0), trebHi = bandDb (with ("treble", 1.0f), 3000.0);
    std::printf ("  CRUNCH tone stack: BASS %+.1f dB @100 Hz, MIDDLE %+.1f dB @600 Hz, TREBLE %+.1f dB @3 kHz\n",
                 bassHi - bassLo, midHi - midLo, trebHi - trebLo);
    // British-style passive stack: a wide treble/bass range and a gentler middle (like the amps' stack)
    CHECK (bassHi - bassLo > 4.0 && midHi - midLo > 2.0 && trebHi - trebLo > 5.0, "tone knobs too weak");

    // default settings: in the same loudness ballpark as the guitar (no big jump when switching on)
    for (int i = 0; i < (int) d->getParams().size(); ++i)
        d->set (i, d->getParams()[(size_t) i].def);
    d->reset();
    const auto out = run (*d, in).l;
    const double change = 20.0 * std::log10 (rms (out) / rms (in));
    std::printf ("  CRUNCH default level vs. dry guitar: %+.1f dB\n", change);
    CHECK (std::abs (change) < 6.0 && allFinite (out), "level jump %.1f dB", change);
}


void testReverbDamping()
{
    // white-ish noise burst into the Cloud reverb, measure the tail by band
    auto tail = [] (float hi, float lo, float tone)
    {
        gsp::fx::Reverb rv;
        rv.enabled = true;
        rv.set ("mode", 5.0f); // Cloud
        rv.set ("decay", 4.0f);
        rv.set ("mix", 1.0f);
        rv.set ("hidamp", hi);
        rv.set ("lowdamp", lo);
        rv.set ("tone", tone);
        rv.prepare (fs, block);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (-0.5f, 0.5f);
        std::vector<float> in ((size_t) fs * 3, 0.0f);
        for (size_t i = 0; i < (size_t) fs / 4; ++i)
            in[i] = u (rng);
        auto out = run (rv, in).l;
        // keep only the tail (0.75 s .. 3 s)
        return std::vector<float> (out.begin() + (long) (fs * 0.75), out.end());
    };
    const auto base = tail (0.5f, 0.4f, 0.5f);
    const auto noHiDamp = tail (0.0f, 0.4f, 0.5f), fullHiDamp = tail (1.0f, 0.4f, 0.5f);
    const auto noLowDamp = tail (0.5f, 0.0f, 0.5f), fullLowDamp = tail (0.5f, 1.0f, 0.5f);
    const auto bright = tail (0.5f, 0.4f, 1.0f), dark = tail (0.5f, 0.4f, 0.0f);
    const double hi = bandDb (noHiDamp, 5000.0) - bandDb (fullHiDamp, 5000.0);
    const double lo = bandDb (noLowDamp, 120.0) - bandDb (fullLowDamp, 120.0);
    const double tn = (bandDb (bright, 5000.0) - bandDb (bright, 200.0)) - (bandDb (dark, 5000.0) - bandDb (dark, 200.0));
    std::printf ("  Cloud tail: HI DAMP 0->1 removes %.1f dB @5 kHz; LOW DAMP 0->1 removes %.1f dB @120 Hz; TONE 0->1 tilts %+.1f dB (5 kHz vs 200 Hz)\n", hi, lo, tn);
    CHECK (hi > 10.0, "HI DAMP too weak (%.1f dB)", hi);
    CHECK (lo > 6.0, "LOW DAMP too weak (%.1f dB)", lo);
    CHECK (tn > 10.0, "TONE too weak (%.1f dB)", tn);
    CHECK (allFinite (base) && allFinite (noHiDamp) && allFinite (bright), "NaN");
}


void testPedalsOffTheBoard()
{
    gsp::Pedalboard board;
    const int flanger = board.indexOfType ("flanger");
    board.pedal (flanger).enabled = true;
    board.setOnBoard (flanger, false);
    CHECK (! board.pedal (flanger).onBoard.load() && ! board.pedal (flanger).enabled.load(), "taken off the board = switched off");
    const auto saved = juce::JSON::parse (juce::JSON::toString (board.toVar()));
    gsp::Pedalboard restored;
    restored.fromVar (saved);
    CHECK (! restored.pedal (flanger).onBoard.load() && restored.pedal (restored.indexOfType ("reverb")).onBoard.load(), "saved and restored");
    // presets saved before this option existed: every pedal stays on the board
    auto* old = saved.getDynamicObject()->getProperty ("pedals").getDynamicObject()->getProperty ("flanger").getDynamicObject();
    old->removeProperty ("onBoard");
    gsp::Pedalboard fromOld;
    fromOld.fromVar (saved);
    CHECK (fromOld.pedal (flanger).onBoard.load(), "old preset");
}

void testCompressor()
{
    auto c = make<gsp::fx::Compressor>();
    c->enabled = true;
    c->set ("sustain", 0.8f);
    std::vector<float> in;
    auto quiet = sine ((int) fs / 2, 330.0, 0.02f), loud = sine ((int) fs / 2, 330.0, 0.5f);
    in.insert (in.end(), loud.begin(), loud.end());
    in.insert (in.end(), quiet.begin(), quiet.end());
    const auto out = run (*c, in);
    const double inRange = 20 * std::log10 (rms (in, 12000, 24000) / rms (in, 36000, 48000));
    const double outRange = 20 * std::log10 (rms (out.l, 12000, 24000) / rms (out.l, 36000, 48000));
    std::printf ("  loud/quiet difference %.1f dB in -> %.1f dB out\n", inRange, outRange);
    CHECK (outRange < inRange - 8.0, "compressor does not reduce dynamics");
}

void testTremoloSync()
{
    auto t = make<gsp::fx::Tremolo>();
    t->enabled = true;
    t->set ("depth", 1.0f);
    t->set ("shape", 0.0f);
    gsp::fx::TempoClock clock;
    clock.bpm = 120.0;
    t->setTempoClock (&clock);
    t->set ("sync", 1.0f);
    t->set ("division", (float) gsp::fx::Subdivision::Quarter);
    std::vector<float> dc ((size_t) fs * 2, 0.5f);
    const auto out = run (*t, dc);
    // find two consecutive minima -> period
    std::vector<size_t> minima;
    for (size_t i = 1; i + 1 < out.l.size(); ++i)
        if (out.l[i] < 0.01f && out.l[i] <= out.l[i - 1] && out.l[i] < out.l[i + 1])
            if (minima.empty() || i - minima.back() > 1000) minima.push_back (i);
    const double period = minima.size() >= 3 ? (double) (minima[2] - minima[1]) / fs : -1;
    std::printf ("  TAP 120 BPM 1/4 -> tremolo period %.3f s (expected 0.500)\n", period);
    CHECK (std::abs (period - 0.5) < 0.005, "period %.3f", period);
    CHECK (peak (out.l) > 0.45f, "depth range wrong");
}

void testTapTempo()
{
    gsp::TapTempo tap;
    double bpm = 0;
    for (double t : { 10.0, 10.5, 11.0, 11.5 }) bpm = tap.tap (t);
    CHECK (std::abs (bpm - 120.0) < 0.01, "4 taps 0.5 s apart -> %.2f BPM", bpm);
    // a long pause starts over
    CHECK (tap.tap (20.0) < 1.0, "a tap after a long pause should start over");
    bpm = tap.tap (20.75);
    CHECK (std::abs (bpm - 80.0) < 0.01, "after a pause: %.2f BPM", bpm);
    std::printf ("  taps every 0.5 s -> 120 BPM; new taps every 0.75 s -> %.1f BPM\n", bpm);
}

void testOrderAndPresets()
{
    gsp::Pedalboard a;
    const int reverb = a.indexOfType ("reverb"), od = a.indexOfType ("overdrive");
    a.movePedal (reverb, 0);  // reverb first, before the amp
    a.pedal (od).enabled = true;
    a.pedal (od).set ("drive", 0.77f);
    a.tempo().bpm = 97.0;

    const auto json = juce::JSON::toString (a.toVar());
    gsp::Pedalboard b;
    b.fromVar (juce::JSON::parse (json));
    CHECK (b.getOrder() == a.getOrder(), "order not restored");
    CHECK (b.pedal (od).enabled.load(), "enabled not restored");
    CHECK (std::abs (b.pedal (od).get ("drive") - 0.77f) < 1e-6f, "param not restored");
    CHECK (std::abs (b.tempo().bpm.load() - 97.0) < 1e-9, "bpm not restored");

    // invalid order is ignored
    auto before = b.getOrder();
    b.setOrder ({ 0, 1, 2 });
    CHECK (b.getOrder() == before, "invalid order accepted");

    // the audio thread runs pedals in the new order: reverb now comes before the AMP block
    gsp::Pedalboard c;
    c.prepare (fs, block);
    c.fromVar (juce::JSON::parse (json));
    c.pedal (reverb).enabled = true;
    std::vector<float> l ((size_t) block, 0.0f), r ((size_t) block, 0.0f);
    l[0] = r[0] = 1.0f;
    float energyAtAmp = 0.0f;
    c.process (l.data(), r.data(), block, [&] (float* al, float*, int n)
    {
        for (int i = 1; i < n; ++i) energyAtAmp += al[i] * al[i]; // reverb tail already present
    });
    CHECK (c.getOrder().front() == reverb, "reverb not first");
    CHECK (energyAtAmp > 0.0f, "AMP block did not receive the reverb output");
    std::printf ("  order, enabled state, parameters and BPM survive save/load\n");

    // a board saved by an older version that lacks a pedal keeps its order; the missing
    // pedal goes back to its default place (the reverb after the delay)
    {
        gsp::Pedalboard old;
        auto v = juce::JSON::parse (json);
        juce::Array<juce::var> kept;
        for (const auto& item : *v["order"].getArray())
            if (item.toString() != "delay")
                kept.add (item);
        v.getDynamicObject()->setProperty ("order", kept);
        old.fromVar (v);
        const auto order = old.getOrder();
        const auto tremPos = std::find (order.begin(), order.end(), old.indexOfType ("tremolo"));
        CHECK (order.front() == reverb, "old saved order was discarded");
        CHECK (tremPos + 1 != order.end() && *(tremPos + 1) == old.indexOfType ("delay"), "missing pedal not placed in its default spot");
        std::printf ("  order saved by an older version is kept; a missing pedal goes to its default place\n");
    }
}


void testDualDelay()
{
    using gsp::fx::Delay;
    auto d = make<Delay>();
    d->enabled = true;
    d->set ("mode", (float) Delay::Dual);
    d->set ("mix", 1.0f);
    d->set ("feedback", 0.0f);
    d->set ("mod", 0.0f);
    d->set ("tone", 1.0f);
    d->set ("stereo", (float) Delay::LeftRight);
    d->set ("time", 300.0f);
    d->set ("time2", 450.0f);
    d->reset();
    // dry gain at mix 1 is 0.5: look for the echoes after the impulse
    auto out = run (*d, impulse ((int) fs));
    const size_t hitL = argmaxAbs (out.l, 100, out.l.size()), hitR = argmaxAbs (out.r, 100, out.r.size());
    std::printf ("  L / R: delay 1 on L at %zu (expected %d), delay 2 on R at %zu (expected %d)\n", hitL, (int) (0.3 * fs), hitR, (int) (0.45 * fs));
    CHECK (std::abs ((long) hitL - (long) (0.3 * fs)) <= 3, "L echo at %zu", hitL);
    CHECK (std::abs ((long) hitR - (long) (0.45 * fs)) <= 3, "R echo at %zu", hitR);
    CHECK (peak (out.r, 100, (size_t) (0.4 * fs)) < 1e-4f && peak (out.l, (size_t) (0.4 * fs), out.l.size()) < 1e-4f, "delays leak across sides in L / R");

    // TAP sync: 120 BPM, delay 1 = 1/4 (0.5 s), delay 2 = 1/8 dotted (0.375 s)
    gsp::fx::TempoClock clock;
    clock.bpm = 120.0;
    d->setTempoClock (&clock);
    d->set ("sync", 1.0f);
    d->set ("division", (float) gsp::fx::Subdivision::Quarter);
    d->set ("division2", (float) gsp::fx::Subdivision::DottedEighth);
    d->reset();
    out = run (*d, impulse ((int) fs));
    const size_t sL = argmaxAbs (out.l, 100, out.l.size()), sR = argmaxAbs (out.r, 100, out.r.size());
    std::printf ("  TAP 120 BPM: delay 1 1/4 at %zu (expected %d), delay 2 1/8 pontuada at %zu (expected %d)\n", sL, (int) (0.5 * fs), sR, (int) (0.375 * fs));
    CHECK (std::abs ((long) sL - (long) (0.5 * fs)) <= 3, "synced delay 1 at %zu", sL);
    CHECK (std::abs ((long) sR - (long) (0.375 * fs)) <= 3, "synced delay 2 at %zu", sR);
    d->set ("sync", 0.0f);

    // Ping-pong: every repeat changes side at its own time.
    // delay 1 (200 ms): L 200, R 400, L 600, R 800 ...; delay 2 (350 ms): R 350, L 700, R 1050 ...
    d->set ("stereo", (float) Delay::DualPingPong);
    d->set ("feedback", 0.7f);
    d->set ("time", 200.0f);
    d->set ("time2", 350.0f);
    d->reset();
    out = run (*d, impulse ((int) fs * 2));
    auto at = [&] (const std::vector<float>& v, double ms) { const size_t c = (size_t) (ms * 0.001 * fs); return peak (v, c - 40, c + 40); };
    std::printf ("  ping-pong: 200 ms L %.2f R %.2f | 350 ms L %.2f R %.2f | 400 ms L %.2f R %.2f | 700 ms L %.2f R %.2f\n",
                 at (out.l, 200), at (out.r, 200), at (out.l, 350), at (out.r, 350), at (out.l, 400), at (out.r, 400), at (out.l, 700), at (out.r, 700));
    CHECK (at (out.l, 200) > 0.3f && at (out.r, 200) < 0.01f, "delay 1 first repeat should be left only");
    CHECK (at (out.r, 350) > 0.3f && at (out.l, 350) < 0.01f, "delay 2 first repeat should be right only");
    CHECK (at (out.r, 400) > 0.15f && at (out.l, 400) < 0.01f, "delay 1 second repeat should be right only");
    CHECK (at (out.l, 700) > 0.15f && at (out.r, 700) < 0.01f, "delay 2 second repeat should be left only");
    CHECK (at (out.l, 600) > 0.05f && at (out.r, 800) > 0.03f, "repeats die too fast");

    // Series: delay 2 repeats what delay 1 plays (300 ms + 200 ms = first R echo at 500 ms)
    d->set ("stereo", (float) Delay::LeftRight);
    d->set ("config", (float) Delay::Series);
    d->set ("feedback", 0.0f);
    d->set ("time", 300.0f);
    d->set ("time2", 200.0f);
    d->reset();
    out = run (*d, impulse ((int) fs));
    std::printf ("  series: R at 200 ms %.3f, at 500 ms %.3f\n", at (out.r, 200), at (out.r, 500));
    CHECK (at (out.r, 200) < 1e-3f && at (out.r, 500) > 0.3f, "series does not chain the delays");
    d->set ("config", (float) Delay::Parallel);

    // stability: max repeats, every wiring
    for (int config = 0; config < 2; ++config)
        for (int stereo = 0; stereo < 2; ++stereo)
        {
            d->set ("config", (float) config); d->set ("stereo", (float) stereo);
            d->set ("feedback", 1.0f); d->set ("mod", 1.0f);
            d->set ("time", 120.0f); d->set ("time2", 170.0f);
            d->reset();
            const auto s = run (*d, sine ((int) fs * 4, 330.0, 0.5f));
            CHECK (allFinite (s.l) && allFinite (s.r), "NaN with config %d stereo %d", config, stereo);
            CHECK (peak (s.l) < 8.0f && peak (s.r) < 8.0f, "runaway with config %d stereo %d: %.1f", config, stereo, std::max (peak (s.l), peak (s.r)));
        }
    std::printf ("  max repeats, parallel/series x L-R/ping-pong: stable\n");
}

void testDelayIsStereo()
{
    // with a mono guitar in, the regular voicings still give left and right different repeats
    using gsp::fx::Delay;
    for (int mode : { (int) Delay::Digital, (int) Delay::Analog, (int) Delay::Tape, (int) Delay::Modulated })
    {
        auto d = make<Delay>();
        d->enabled = true;
        d->set ("mode", (float) mode);
        d->set ("mix", 1.0f);
        d->set ("feedback", 0.5f);
        d->set ("time", 250.0f);
        d->reset();
        const auto in = guitarLikeSignal ((int) fs, fs);
        std::vector<float> padded (in);
        padded.resize ((size_t) fs * 3, 0.0f);
        const auto out = run (*d, padded);
        double lr = 0, ll = 0, rr = 0;
        for (size_t i = (size_t) fs; i < out.l.size(); ++i) { lr += out.l[i] * out.r[i]; ll += out.l[i] * out.l[i]; rr += out.r[i] * out.r[i]; }
        const double corr = lr / std::sqrt (ll * rr + 1e-30);
        std::printf ("  %s: L/R correlation of the repeats %.2f\n", Delay::modeNames()[(size_t) mode].c_str(), corr);
        CHECK (corr < 0.8, "%s repeats are mono (corr %.2f)", Delay::modeNames()[(size_t) mode].c_str(), corr);
    }
}

void testStereoEndToEnd()
{
    // mono guitar -> AMP -> delay (Dual, ping-pong) -> reverb (Cloud): the output is wide stereo
    gsp::Pedalboard board;
    board.prepare (fs, block);
    auto& delay = board.pedal (board.indexOfType ("delay"));
    auto& reverb = board.pedal (board.indexOfType ("reverb"));
    delay.enabled = true;
    delay.set ("mode", (float) gsp::fx::Delay::Dual);
    delay.set ("mix", 0.5f);
    reverb.enabled = true;
    reverb.set ("mode", (float) gsp::fx::Reverb::Cloud);
    reverb.set ("mix", 0.4f);
    // a short noisy pluck (a steady tone would line up by chance at these delay times)
    std::vector<float> in ((size_t) fs * 3, 0.0f);
    std::mt19937 rng (3);
    std::normal_distribution<float> nd (0.0f, 0.2f);
    for (size_t i = 0; i < (size_t) (0.2 * fs); ++i) in[i] = nd (rng) * (float) std::exp (-(double) i / (0.05 * fs));
    std::vector<float> l = in, r = in;
    for (size_t s = 0; s + block <= l.size(); s += block)
        board.process (l.data() + s, r.data() + s, block, [] (float* al, float* ar, int n)
        {
            for (int i = 0; i < n; ++i) ar[i] = al[i] = 0.5f * (al[i] + ar[i]); // the amp is mono
        });
    double lr = 0, ll = 0, rr = 0;
    for (size_t i = (size_t) (0.25 * fs); i < l.size(); ++i) { lr += l[i] * r[i]; ll += l[i] * l[i]; rr += r[i] * r[i]; }
    const double corr = lr / std::sqrt (ll * rr + 1e-30);
    std::printf ("  after the note: L/R correlation %.2f (1 = mono)\n", corr);
    CHECK (corr < 0.5, "the output is not stereo (corr %.2f)", corr);
}

void testDualDelayPresetMigration()
{
    // a preset from 0.5 with the old separate dual delay pedal on: it becomes the delay in Dual mode
    const auto v = juce::JSON::parse (R"({ "bpm": 100, "order": ["compressor", "amp", "delay", "dualdelay", "reverb"],
        "pedals": { "dualdelay": { "enabled": true, "onBoard": true,
            "params": { "timeL": 333, "timeR": 444, "feedbackL": 0.45, "levelL": 0.4, "cross": 1.0, "sync": 0 } } } })");
    gsp::Pedalboard board;
    board.fromVar (v);
    auto& d = board.pedal (board.indexOfType ("delay"));
    std::printf ("  old dual delay preset -> delay mode %d, time %.0f / %.0f ms, ping-pong %d\n",
                 d.choice (d.indexOf ("mode")), d.get ("time"), d.get ("time2"), d.choice (d.indexOf ("stereo")));
    CHECK (d.enabled.load() && d.choice (d.indexOf ("mode")) == gsp::fx::Delay::Dual, "not migrated to Dual");
    CHECK (std::abs (d.get ("time") - 333.0f) < 0.01f && std::abs (d.get ("time2") - 444.0f) < 0.01f, "times not migrated");
    CHECK (std::abs (d.get ("feedback") - 0.45f) < 1e-6f && d.choice (d.indexOf ("stereo")) == gsp::fx::Delay::DualPingPong, "settings not migrated");
}

void testCpuBudget()
{
    gsp::Pedalboard board;
    for (int i = 0; i < board.size(); ++i) board.pedal (i).enabled = true;
    board.pedal (board.indexOfType ("reverb")).set ("mode", (float) gsp::fx::Reverb::Shimmer);
    board.pedal (board.indexOfType ("delay")).set ("mode", (float) gsp::fx::Delay::Tape);
    const int small = 64;
    board.prepare (fs, small);
    auto in = guitarLikeSignal ((int) fs * 5, fs);
    std::vector<float> r = in;
    const auto start = std::chrono::steady_clock::now();
    for (size_t s = 0; s + small <= in.size(); s += small)
        board.process (in.data() + s, r.data() + s, small, [] (float*, float*, int) {});
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    const double load = secs / 5.0 * 100.0;
    std::printf ("  all %d pedals on (shimmer + tape), 64-sample buffer: %.1f%% of one CPU core\n", board.size(), load);
    CHECK (load < 50.0, "too slow: %.1f%%", load);
}
} // namespace


void testCloudReverb()
{
    // Cloud: a slow swell instead of a sharp attack, a dense smooth tail, fuller than the Hall,
    // and wide stereo
    struct Result { double tail; size_t peakMs; double kurtosis; double corr; };
    auto measure = [] (int mode)
    {
        gsp::fx::Reverb rv;
        rv.enabled = true;
        rv.set ("mode", (float) mode);
        rv.set ("decay", 3.0f);
        rv.set ("mix", 1.0f);
        rv.set ("predelay", 0.0f);
        rv.prepare (fs, block);
        std::mt19937 rng (5);
        std::normal_distribution<float> nd (0.0f, 0.2f);
        std::vector<float> in ((size_t) fs * 2, 0.0f);
        for (size_t i = 0; i < (size_t) (0.3 * fs); ++i) in[i] = nd (rng);
        auto out = run (rv, in);
        Result res {};
        res.tail = rms (out.l, (size_t) (0.4 * fs), (size_t) (1.5 * fs));
        rv.reset();
        auto imp = run (rv, impulse ((int) fs * 2));
        imp.l[0] -= 0.5f; imp.r[0] -= 0.5f;
        std::vector<double> env;
        for (size_t k = 0; k + 480 < imp.l.size(); k += 480) env.push_back (rms (imp.l, k, k + 480));
        res.peakMs = (size_t) std::distance (env.begin(), std::max_element (env.begin(), env.end())) * 10;
        double m2 = 0, m4 = 0, lr = 0, rr = 0;
        const size_t a = (size_t) (0.3 * fs), n = (size_t) (0.15 * fs);
        for (size_t i = a; i < a + n; ++i) { const double v = imp.l[i]; m2 += v * v; m4 += v * v * v * v; }
        res.kurtosis = (m4 / n) / ((m2 / n) * (m2 / n)); // 3 = noise-like (fully dense)
        m2 = 0;
        for (size_t i = 2000; i < imp.l.size(); ++i) { lr += imp.l[i] * imp.r[i]; m2 += imp.l[i] * imp.l[i]; rr += imp.r[i] * imp.r[i]; }
        res.corr = lr / std::sqrt (m2 * rr);
        return res;
    };
    const auto hall = measure (gsp::fx::Reverb::Hall), cloud = measure (gsp::fx::Reverb::Cloud);
    std::printf ("  Hall : tail rms %.3f, swell peaks at %zu ms, density (kurtosis) %.1f, L/R corr %.2f\n", hall.tail, hall.peakMs, hall.kurtosis, hall.corr);
    std::printf ("  Cloud: tail rms %.3f, swell peaks at %zu ms, density (kurtosis) %.1f, L/R corr %.2f\n", cloud.tail, cloud.peakMs, cloud.kurtosis, cloud.corr);
    CHECK (cloud.peakMs >= 150 && cloud.peakMs > hall.peakMs, "Cloud has no slow swell (%zu ms)", cloud.peakMs);
    CHECK (cloud.tail > hall.tail * 1.2, "Cloud tail not fuller than the Hall");
    CHECK (cloud.tail > 0.06, "Cloud tail too quiet (%.3f)", cloud.tail);
    CHECK (cloud.kurtosis < 4.5, "Cloud tail is grainy (kurtosis %.1f)", cloud.kurtosis);
    CHECK (std::abs (cloud.corr) < 0.4, "Cloud tail not wide (corr %.2f)", cloud.corr);
}

void testReverbTrueStereo()
{
    // a signal only on the left comes back on both sides, but mostly on its own side first
    gsp::fx::Reverb rv;
    rv.enabled = true;
    rv.set ("mode", (float) gsp::fx::Reverb::Cloud);
    rv.set ("mix", 1.0f);
    rv.prepare (fs, block);
    Stereo s { impulse ((int) fs), std::vector<float> ((size_t) fs, 0.0f) };
    for (size_t i = 0; i < s.l.size(); i += block)
        rv.process (s.l.data() + i, s.r.data() + i, block);
    s.l[0] -= 0.5f;
    const double early = rms (s.l, (size_t) (0.09 * fs), (size_t) (0.3 * fs)), earlyR = rms (s.r, (size_t) (0.09 * fs), (size_t) (0.3 * fs));
    std::printf ("  left-only input, 90..300 ms: L %.4f R %.4f; later both sides ring (R %.4f)\n", early, earlyR, rms (s.r, (size_t) (0.3 * fs), s.r.size()));
    CHECK (early > 2.0 * earlyR, "input side is not kept (L %.4f R %.4f)", early, earlyR);
    CHECK (rms (s.r, (size_t) (0.3 * fs), s.r.size()) > 1e-3, "the tail does not spread to the other side");
}

void runEffectTests()
{
    runTest ("Pedals: every pedal and mode is stable", testAllPedalsStable);
    runTest ("Pedals: bypass is transparent", testBypassIsTransparent);
    runTest ("Pedals: on/off switching without clicks", testSwitchingIsClickFree);
    runTest ("Delay: time and TAP sync", testDelayTiming);
    runTest ("Delay Dual: two times, ping-pong, series, stability", testDualDelay);
    runTest ("Delay: regular voicings are stereo", testDelayIsStereo);
    runTest ("Delay Dual: old dual delay presets are converted", testDualDelayPresetMigration);
    runTest ("Stereo end to end: delay + reverb after the amp", testStereoEndToEnd);
    runTest ("Pedalboard: pedals taken off the board", testPedalsOffTheBoard);
    runTest ("Delay: ping pong alternates sides", testPingPong);
    runTest ("Delay: reverse", testReverseDelay);
    runTest ("Reverb: decay time and stereo", testReverbDecay);
    runTest ("Reverb: Cloud swell, density, level and width", testCloudReverb);
    runTest ("Reverb: true stereo input", testReverbTrueStereo);
    runTest ("Reverb: shimmer cannot run away", testShimmerStable);
    runTest ("Reverb: tail keeps ringing when switched off", testReverbTailWhenBypassed);
    runTest ("Drives: gain adds distortion, low aliasing", testDrives);
    runTest ("Drives: CRUNCH bass/middle/treble and level", testCrunchToneStack);
    runTest ("Reverb: HI DAMP, LOW DAMP and TONE", testReverbDamping);
    runTest ("Compressor reduces dynamics", testCompressor);
    runTest ("Tremolo follows TAP tempo", testTremoloSync);
    runTest ("TAP tempo", testTapTempo);
    runTest ("Pedal order and presets", testOrderAndPresets);
    runTest ("CPU budget", testCpuBudget);
}
