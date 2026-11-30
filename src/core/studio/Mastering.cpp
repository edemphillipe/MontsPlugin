#include "studio/Mastering.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace gsp::studio
{
namespace
{
constexpr double pi = juce::MathConstants<double>::pi;

// direct form I biquad in double precision (normalised, a0 = 1)
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double run (double x) noexcept
    {
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
};

// ITU-R BS.1770 K-weighting for any sample rate (pre-filter shelf + RLB high-pass)
std::pair<Biquad, Biquad> kWeighting (double fs)
{
    Biquad shelf, hp;
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (pi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
        hp.a1 = 2.0 * (K * K - 1.0) / a0;
        hp.a2 = (1.0 - K / Q + K * K) / a0;
    }
    return { shelf, hp };
}

// RBJ cookbook filters
Biquad rbj (int type, double fs, double f0, double q, double gainDb)
{
    const double A = std::pow (10.0, gainDb / 40.0), w = 2.0 * pi * f0 / fs, c = std::cos (w), s = std::sin (w), alpha = s / (2.0 * q);
    double b0, b1, b2, a0, a1, a2;
    if (type == 0) // high-pass
    {
        b0 = (1 + c) / 2; b1 = -(1 + c); b2 = (1 + c) / 2; a0 = 1 + alpha; a1 = -2 * c; a2 = 1 - alpha;
    }
    else if (type == 1) // peak
    {
        b0 = 1 + alpha * A; b1 = -2 * c; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * c; a2 = 1 - alpha / A;
    }
    else // high shelf
    {
        const double sq = 2.0 * std::sqrt (A) * alpha;
        b0 = A * ((A + 1) + (A - 1) * c + sq); b1 = -2 * A * ((A - 1) + (A + 1) * c); b2 = A * ((A + 1) + (A - 1) * c - sq);
        a0 = (A + 1) - (A - 1) * c + sq; a1 = 2 * ((A - 1) - (A + 1) * c); a2 = (A + 1) - (A - 1) * c - sq;
    }
    Biquad b;
    b.b0 = b0 / a0; b.b1 = b1 / a0; b.b2 = b2 / a0; b.a1 = a1 / a0; b.a2 = a2 / a0;
    return b;
}

int channelsOf (const juce::AudioBuffer<float>& b) { return juce::jmin (2, b.getNumChannels()); }

// mean square of the K-weighted signal (summed over channels) for each 400 ms block, 75 % overlap
std::vector<double> blockPowers (const juce::AudioBuffer<float>& buffer, double fs)
{
    const int n = buffer.getNumSamples(), step = (int) std::lround (fs * 0.1), len = 4 * step;
    std::vector<double> sumPerStep ((size_t) (n / step + 1), 0.0);
    for (int ch = 0; ch < channelsOf (buffer); ++ch)
    {
        auto [shelf, hp] = kWeighting (fs);
        const float* x = buffer.getReadPointer (ch);
        for (int i = 0; i < n; ++i)
        {
            const double y = hp.run (shelf.run (x[i]));
            sumPerStep[(size_t) (i / step)] += y * y;
        }
    }
    std::vector<double> blocks;
    for (int s = 0; (s + 4) * step <= n; ++s)
        blocks.push_back ((sumPerStep[(size_t) s] + sumPerStep[(size_t) s + 1] + sumPerStep[(size_t) s + 2] + sumPerStep[(size_t) s + 3]) / len);
    if (blocks.empty() && n > 0) // shorter than 400 ms: one block
    {
        double sum = 0.0;
        for (auto v : sumPerStep) sum += v;
        blocks.push_back (sum / n);
    }
    return blocks;
}

double lufsOf (double power) { return power > 0.0 ? -0.691 + 10.0 * std::log10 (power) : -100.0; }

// 4x oversampled peak with a 32-tap windowed-sinc interpolator per phase
double truePeak (const juce::AudioBuffer<float>& buffer)
{
    constexpr int over = 4, half = 16;
    double taps[over][2 * half];
    for (int p = 0; p < over; ++p)
        for (int k = 0; k < 2 * half; ++k)
        {
            const double t = (k - half + 1) - (double) p / over; // distance from the interpolated point
            const double sinc = std::abs (t) < 1e-12 ? 1.0 : std::sin (pi * t) / (pi * t);
            const double win = 0.5 + 0.5 * std::cos (pi * t / (half + 1));
            taps[p][k] = sinc * win;
        }
    double peak = 0.0;
    for (int ch = 0; ch < channelsOf (buffer); ++ch)
    {
        const float* x = buffer.getReadPointer (ch);
        const int n = buffer.getNumSamples();
        for (int i = 0; i < n; ++i)
        {
            const double s = std::abs ((double) x[i]);
            peak = std::max (peak, s);
            if (s < peak * 0.5) // an inter-sample peak can't be twice the samples around it
                continue;
            for (int p = 1; p < over; ++p)
            {
                double acc = 0.0;
                for (int k = 0; k < 2 * half; ++k)
                {
                    const int j = i + k - half + 1;
                    if (j >= 0 && j < n)
                        acc += taps[p][k] * x[j];
                }
                peak = std::max (peak, std::abs (acc));
            }
        }
    }
    return peak;
}

double toDb (double g) { return g > 1e-10 ? 20.0 * std::log10 (g) : -200.0; }

void applyEq (juce::AudioBuffer<float>& b, double fs)
{
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
    {
        Biquad hp = rbj (0, fs, 30.0, 0.707, 0.0), mud = rbj (1, fs, 250.0, 1.0, -1.0), air = rbj (2, fs, juce::jmin (10000.0, fs * 0.4), 0.707, 1.0);
        float* x = b.getWritePointer (ch);
        for (int i = 0; i < b.getNumSamples(); ++i)
            x[i] = (float) air.run (mud.run (hp.run (x[i])));
    }
}

// stereo-linked 2:1 compressor, threshold a few dB under the loud parts of this song; returns max reduction in dB
double applyGlue (juce::AudioBuffer<float>& b, double fs)
{
    const int n = b.getNumSamples(), chs = channelsOf (b);
    // short-term levels (400 ms RMS) of the song to place the threshold
    const int len = (int) (fs * 0.4);
    std::vector<double> levels;
    for (int s = 0; s + len <= n; s += len / 2)
    {
        double sum = 0.0;
        for (int ch = 0; ch < chs; ++ch)
            for (int i = s; i < s + len; ++i)
                sum += (double) b.getSample (ch, i) * b.getSample (ch, i);
        const double db = 10.0 * std::log10 (sum / (len * chs) + 1e-20);
        if (db > -70.0)
            levels.push_back (db);
    }
    if (levels.empty())
        return 0.0;
    std::sort (levels.begin(), levels.end());
    const double loud = levels[(size_t) (0.95 * (levels.size() - 1))];
    const double threshold = loud - 5.0, ratio = 2.0, knee = 6.0, maxReduction = 4.0;

    const double detCoef = std::exp (-1.0 / (0.010 * fs));            // 10 ms RMS detector
    const double att = std::exp (-1.0 / (0.030 * fs)), rel = std::exp (-1.0 / (0.250 * fs));
    double power = 0.0, gr = 0.0, worst = 0.0;
    for (int i = 0; i < n; ++i)
    {
        double sq = 0.0;
        for (int ch = 0; ch < chs; ++ch)
            sq = std::max (sq, (double) b.getSample (ch, i) * b.getSample (ch, i));
        power = detCoef * power + (1.0 - detCoef) * sq;
        const double level = 10.0 * std::log10 (power + 1e-20) + 3.0; // RMS of a sine reads its peak level
        const double over = level - threshold;
        double target = 0.0;
        if (over > knee / 2)
            target = over * (1.0 - 1.0 / ratio);
        else if (over > -knee / 2)
            target = (1.0 - 1.0 / ratio) * (over + knee / 2) * (over + knee / 2) / (2.0 * knee);
        target = std::min (target, maxReduction);
        gr = target > gr ? att * gr + (1.0 - att) * target : rel * gr + (1.0 - rel) * target;
        worst = std::max (worst, gr);
        const float g = (float) std::pow (10.0, -gr / 20.0);
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            b.setSample (ch, i, b.getSample (ch, i) * g);
    }
    return worst;
}

// look-ahead peak limiter (offline, so the gain can start falling before each peak); returns max reduction in dB
double applyLimiter (juce::AudioBuffer<float>& b, double fs, double ceiling)
{
    const int n = b.getNumSamples(), chs = b.getNumChannels();
    const int L = juce::jmax (2, (int) (fs * 0.0015)); // 1.5 ms
    std::vector<double> req ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        double p = 0.0;
        for (int ch = 0; ch < chs; ++ch)
            p = std::max (p, (double) std::abs (b.getSample (ch, i)));
        req[(size_t) i] = p > ceiling ? ceiling / p : 1.0;
    }
    // m[i] = min of req over [i-L, i+L]
    std::vector<double> m ((size_t) n);
    std::deque<int> q;
    for (int i = 0, j = 0; i < n; ++i)
    {
        for (; j < n && j <= i + L; ++j)
        {
            while (! q.empty() && req[(size_t) q.back()] >= req[(size_t) j])
                q.pop_back();
            q.push_back (j);
        }
        while (q.front() < i - L)
            q.pop_front();
        m[(size_t) i] = req[(size_t) q.front()];
    }
    // smooth attack: average of m over [i-L/2, i+L/2] (never above req[i]); slow release
    const int h = L / 2;
    std::vector<double> prefix ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i)
        prefix[(size_t) i + 1] = prefix[(size_t) i] + m[(size_t) i];
    const double rel = std::exp (-1.0 / (0.080 * fs));
    double g = 1.0, worst = 1.0;
    for (int i = 0; i < n; ++i)
    {
        const int a = std::max (0, i - h), z = std::min (n - 1, i + h);
        const double avg = std::min ((prefix[(size_t) z + 1] - prefix[(size_t) a]) / (z - a + 1), req[(size_t) i]);
        g = std::min (avg, rel * g + (1.0 - rel) * avg);
        worst = std::min (worst, g);
        for (int ch = 0; ch < chs; ++ch)
            b.setSample (ch, i, (float) (b.getSample (ch, i) * g));
    }
    return -toDb (worst);
}
} // namespace

double measureLufs (const juce::AudioBuffer<float>& buffer, double fs)
{
    const auto blocks = blockPowers (buffer, fs);
    double sum = 0.0;
    int count = 0;
    for (auto p : blocks)
        if (lufsOf (p) > -70.0) { sum += p; ++count; }
    if (count == 0)
        return -100.0;
    const double relGate = lufsOf (sum / count) - 10.0;
    sum = 0.0;
    count = 0;
    for (auto p : blocks)
        if (lufsOf (p) > -70.0 && lufsOf (p) > relGate) { sum += p; ++count; }
    return count > 0 ? lufsOf (sum / count) : -100.0;
}

double measureTruePeakDb (const juce::AudioBuffer<float>& buffer, double)
{
    return toDb (truePeak (buffer));
}

bool masterMix (juce::AudioBuffer<float>& buffer, double fs, const MasterSettings& settings, MasterReport& report)
{
    report = {};
    report.inputLufs = measureLufs (buffer, fs);
    report.inputTruePeakDb = measureTruePeakDb (buffer, fs);
    if (report.inputLufs <= -70.0)
        return false;

    juce::AudioBuffer<float> base (buffer);
    applyEq (base, fs);
    report.compressionDb = applyGlue (base, fs);

    const double ceiling = std::pow (10.0, settings.ceilingDbtp / 20.0);
    double gainDb = settings.targetLufs - measureLufs (base, fs);
    double margin = 0.3; // dB between the sample ceiling and the true-peak ceiling
    juce::AudioBuffer<float> out;
    for (int iter = 0; iter < 12; ++iter)
    {
        out.makeCopyOf (base);
        out.applyGain ((float) std::pow (10.0, gainDb / 20.0));
        const double limited = applyLimiter (out, fs, ceiling * std::pow (10.0, -margin / 20.0));
        const double tp = measureTruePeakDb (out, fs);
        report.limitingDb = limited;
        report.outputTruePeakDb = tp;
        if (tp > settings.ceilingDbtp + 0.02)
        {
            margin += tp - settings.ceilingDbtp + 0.05;
            continue;
        }
        if (limited > settings.maxLimitingDb + 0.05)
        {
            gainDb -= limited - settings.maxLimitingDb; // too dynamic to get louder without squashing it
            continue;
        }
        report.outputLufs = measureLufs (out, fs);
        const double diff = settings.targetLufs - report.outputLufs;
        if (std::abs (diff) < 0.1)
        {
            report.reachedTarget = true;
            break;
        }
        if (diff > 0.0 && limited > settings.maxLimitingDb - 0.3)
            break; // would need more limiting than allowed
        gainDb += diff;
    }
    report.outputLufs = measureLufs (out, fs);
    report.outputTruePeakDb = measureTruePeakDb (out, fs);
    report.reachedTarget = std::abs (report.outputLufs - settings.targetLufs) < 0.2;
    buffer.makeCopyOf (out);
    return true;
}

} // namespace gsp::studio
