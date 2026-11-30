#include "studio/LatencyCalibrator.h"

#include <algorithm>
#include <cmath>

namespace gsp::studio
{

void LatencyCalibrator::prepare (double sampleRate)
{
    running = false;
    finished = false;
    rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    spacing = (int) std::lround (clickSpacingSeconds * rate);
    clickLength = juce::jmax (16, (int) std::lround (clickSeconds * rate));
    // a short windowed burst (2.5 kHz): sharp correlation peak, gentle on speakers / ears
    click.assign ((size_t) clickLength, 0.0f);
    for (int i = 0; i < clickLength; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / (clickLength - 1));
        click[(size_t) i] = (float) (0.5 * w * std::sin (2.0 * juce::MathConstants<double>::pi * 2500.0 * i / rate));
    }
    total = (numClicks + 1) * spacing; // room for the last click to come back
    recorded.assign ((size_t) total, 0.0f);
}

void LatencyCalibrator::start()
{
    running = false;
    std::fill (recorded.begin(), recorded.end(), 0.0f);
    position = 0;
    finished = false;
    running = true;
}

void LatencyCalibrator::process (const float* in, float* out, int n) noexcept
{
    if (! running.load (std::memory_order_acquire))
        return;
    for (int i = 0; i < n; ++i)
    {
        const int p = position + i;
        float s = 0.0f;
        if (p < total)
        {
            const int k = p / spacing, offset = p % spacing;
            if (k < numClicks && offset < clickLength)
                s = click[(size_t) offset];
            recorded[(size_t) p] = in != nullptr ? in[i] : 0.0f;
        }
        out[i] = s;
    }
    position += n;
    if (position >= total)
    {
        running.store (false, std::memory_order_release);
        finished.store (true, std::memory_order_release);
    }
}

LatencyCalibrator::Result LatencyCalibrator::analyse() const
{
    Result r;
    if (! finished.load() || recorded.empty())
    {
        r.error = juce::String::fromUTF8 ("A medição não terminou.");
        return r;
    }
    float clipPeak = 0.0f;
    for (float s : recorded)
        clipPeak = std::max (clipPeak, std::abs (s));

    const double clickEnergy = [&] { double e = 0.0; for (float c : click) e += (double) c * c; return e; }();
    std::vector<int> delays;
    float weakest = 1.0f;
    for (int k = 0; k < numClicks; ++k)
    {
        // search the whole window after this click (until the next one is sent)
        const int from = k * spacing;
        const int to = std::min (total - clickLength, from + spacing);
        double best = 0.0, bestSigned = 0.0;
        int bestLag = -1;
        double energySum = 0.0;
        for (int i = from; i < from + clickLength && i < total; ++i)
            energySum += (double) recorded[(size_t) i] * recorded[(size_t) i];
        for (int start = from; start < to; ++start)
        {
            double c = 0.0;
            for (int i = 0; i < clickLength; ++i)
                c += (double) recorded[(size_t) (start + i)] * click[(size_t) i];
            // normalised correlation: 1 = exactly the click (any level, either polarity)
            const double norm = c / std::sqrt (std::max (1.0e-12, energySum * clickEnergy));
            if (std::abs (norm) > best)
            {
                best = std::abs (norm);
                bestSigned = c;
                bestLag = start - from;
            }
            // slide the energy window
            const double out = recorded[(size_t) start], in = recorded[(size_t) std::min (total - 1, start + clickLength)];
            energySum = std::max (0.0, energySum - out * out + in * in);
        }
        if (bestLag < 0 || best < 0.6)
            continue;
        delays.push_back (bestLag);
        weakest = std::min (weakest, (float) (std::abs (bestSigned) / clickEnergy * 0.5));
    }

    r.peak = clipPeak;
    if ((int) delays.size() < numClicks - 2)
    {
        r.error = juce::String::fromUTF8 ("Não encontrei os cliques na entrada. Ligue um cabo da saída da interface na entrada "
                                          "escolhida (ou aumente o ganho da entrada) e tente de novo.");
        return r;
    }
    if (clipPeak >= 0.999f)
    {
        r.error = juce::String::fromUTF8 ("O sinal voltou distorcido (clipando). Baixe o volume da saída ou o ganho da entrada e tente de novo.");
        return r;
    }
    if (weakest < 0.002f)
    {
        r.error = juce::String::fromUTF8 ("O sinal voltou muito fraco. Aumente o volume da saída ou o ganho da entrada e tente de novo.");
        return r;
    }
    std::sort (delays.begin(), delays.end());
    const int median = delays[delays.size() / 2];
    r.spread = delays.back() - delays.front();
    if (r.spread > 4)
    {
        r.error = juce::String::fromUTF8 ("As medições não bateram entre si (diferença de ") + juce::String (r.spread)
                  + juce::String::fromUTF8 (" amostras). Pode haver ruído ou som externo; tente de novo.");
        return r;
    }
    r.ok = true;
    r.samples = median;
    r.milliseconds = 1000.0 * median / rate;
    return r;
}

} // namespace gsp::studio
