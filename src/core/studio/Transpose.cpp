#include "studio/Transpose.h"

#include <signalsmith-stretch/signalsmith-stretch.h>

namespace gsp::studio
{

bool renderTransposed (const juce::File& in, const juce::File& out, double semitones,
                       juce::AudioFormatManager& formats, juce::String& error,
                       const std::function<bool (double)>& progress)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (in));
    if (reader == nullptr)
    {
        error = juce::String::fromUTF8 ("Não consegui abrir a música: ") + in.getFileName();
        return false;
    }
    const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
    const auto total = reader->lengthInSamples;
    const double rate = reader->sampleRate;

    signalsmith::stretch::SignalsmithStretch<float> stretch;
    stretch.presetDefault (channels, (float) rate);
    stretch.setTransposeSemitones ((float) semitones);
    const int seekLength = stretch.outputSeekLength (1.0f);
    if (total <= seekLength)
    {
        error = juce::String::fromUTF8 ("A música é curta demais para mudar o tom.");
        return false;
    }

    out.getParentDirectory().createDirectory();
    juce::TemporaryFile temp (out);
    std::unique_ptr<juce::AudioFormatWriter> writer;
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (temp.getFile());
        if (static_cast<juce::FileOutputStream*> (os.get())->failedToOpen())
        {
            error = juce::String::fromUTF8 ("Não consegui gravar o arquivo com o tom novo em ") + out.getParentDirectory().getFullPathName();
            return false;
        }
        juce::WavAudioFormat wav;
        writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}
                                              .withSampleRate (rate)
                                              .withNumChannels (channels)
                                              .withBitsPerSample (32)
                                              .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    }
    if (writer == nullptr)
    {
        error = juce::String::fromUTF8 ("Não consegui criar o arquivo com o tom novo.");
        return false;
    }

    constexpr int block = 16384;
    juce::AudioBuffer<float> inBuf (channels, juce::jmax (block, seekLength)), outBuf (channels, juce::jmax (block, seekLength));
    auto readInto = [&] (juce::int64 from, int n)
    {
        inBuf.clear();
        reader->read (&inBuf, 0, n, from, true, channels > 1);
    };

    // the first seekLength samples prime the stretcher so its output starts at time 0
    readInto (0, seekLength);
    stretch.outputSeek (inBuf.getArrayOfReadPointers(), seekLength);

    juce::int64 pos = seekLength;
    while (pos < total)
    {
        const int n = (int) juce::jmin ((juce::int64) block, total - pos);
        readInto (pos, n);
        stretch.process (inBuf.getArrayOfReadPointers(), n, outBuf.getArrayOfWritePointers(), n);
        if (! writer->writeFromAudioSampleBuffer (outBuf, 0, n))
        {
            error = juce::String::fromUTF8 ("Erro ao gravar o arquivo com o tom novo (disco cheio?).");
            return false;
        }
        pos += n;
        if (progress && ! progress ((double) pos / (double) total))
        {
            error = "Cancelado.";
            return false;
        }
    }
    stretch.flush (outBuf.getArrayOfWritePointers(), seekLength);
    if (! writer->writeFromAudioSampleBuffer (outBuf, 0, seekLength))
    {
        error = juce::String::fromUTF8 ("Erro ao gravar o arquivo com o tom novo (disco cheio?).");
        return false;
    }
    writer.reset();
    if (! temp.overwriteTargetFileWithTemporary())
    {
        error = juce::String::fromUTF8 ("Não consegui salvar ") + out.getFullPathName();
        return false;
    }
    return true;
}

juce::String describeSemitones (int st)
{
    if (st == 0)
        return "0 (tom original)";
    const auto sign = st > 0 ? juce::String ("+") : juce::String ("-");
    const int a = std::abs (st);
    const auto dir = st > 0 ? juce::String ("acima") : juce::String ("abaixo");
    juce::String what;
    if (a == 12)
        what = "uma oitava";
    else if (a == 1)
        what = "meio tom";
    else if (a % 2 == 0)
        what = juce::String (a / 2) + (a == 2 ? " tom" : " tons");
    else
        what = juce::String (a / 2) + juce::String::fromUTF8 (" tom e meio").replace ("tom", a / 2 > 1 ? "tons" : "tom");
    return sign + juce::String (a) + " (" + what + " " + dir + ")";
}

} // namespace gsp::studio
