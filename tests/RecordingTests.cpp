// Recording studio (Phase 3): multitrack recording, latency compensation, playback,
// mixer, re-amp, click, reference music and mix export.

#include "TestUtil.h"

#include "engine/SignalChain.h"
#include "studio/Project.h"
#include "studio/Transpose.h"
#include "studio/Mastering.h"

using namespace gsptest;
using gsp::studio::Project;
using gsp::studio::StudioEngine;

namespace
{
constexpr double fs = 48000.0;
constexpr int block = 256;

// stands in for the guitar chain: a known gain on each side
struct GainChain final : StudioEngine::Chain
{
    float left = 0.5f, right = 0.5f;
    void run (const float* in, float* l, float* r, int n) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            l[i] = in[i] * left;
            r[i] = in[i] * right;
        }
    }
};

juce::File freshFolder (const char* name)
{
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    f.deleteRecursively();
    return f;
}

// run the engine over `input` (live guitar), return the stereo output
std::pair<std::vector<float>, std::vector<float>> runEngine (StudioEngine& e, StudioEngine::Chain& chain, const std::vector<float>& input)
{
    std::vector<float> l (input.size()), r (input.size());
    for (size_t s = 0; s < input.size(); s += block)
    {
        const int n = (int) std::min ((size_t) block, input.size() - s);
        e.process (input.data() + s, l.data() + s, r.data() + s, n, chain);
    }
    return { l, r };
}

std::vector<float> impulseAt (int n, int at, float amp = 1.0f)
{
    std::vector<float> x ((size_t) n, 0.0f);
    x[(size_t) at] = amp;
    return x;
}

int argmaxAbs (const std::vector<float>& v)
{
    int best = 0;
    for (size_t i = 1; i < v.size(); ++i)
        if (std::abs (v[i]) > std::abs (v[(size_t) best]))
            best = (int) i;
    return best;
}

std::vector<float> readChannel (const juce::File& f, int channel, double* rateOut = nullptr)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr)
        return {};
    juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
    if (rateOut != nullptr)
        *rateOut = r->sampleRate;
    const int ch = juce::jmin (channel, b.getNumChannels() - 1);
    return std::vector<float> (b.getReadPointer (ch), b.getReadPointer (ch) + b.getNumSamples());
}

void testRecordAndPlayBack()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    CHECK (project.open (freshFolder ("gsp_rec_test1"), err), "%s", err.toRawUTF8());
    project.setLatencySamples (100); // the interface reports 100 samples round trip

    GainChain chain;
    // record one second: a click at 1000 on the live input
    CHECK (project.record (-1, err), "%s", err.toRawUTF8());
    runEngine (engine, chain, impulseAt ((int) fs, 1000));
    project.stop();
    CHECK (project.session().tracks.size() == 1, "tracks %d", (int) project.session().tracks.size());
    const auto& t = project.session().tracks[0];
    CHECK (std::abs (t.clips[0].diStart * fs + 100.0) < 0.01, "start %.3f samples", t.clips[0].diStart * fs);
    CHECK (engine.droppedSamples() == 0, "dropped %lld", (long long) engine.droppedSamples());

    // the files: DI = the raw input, processed = the chain output
    const auto di = readChannel (project.fileFor (t.clips[0].diFile), 0);
    const auto wetL = readChannel (project.fileFor (t.clips[0].wetFile), 0);
    const auto wetR = readChannel (project.fileFor (t.clips[0].wetFile), 1);
    CHECK (di.size() == (size_t) fs && wetL.size() == (size_t) fs, "lengths %d %d", (int) di.size(), (int) wetL.size());
    CHECK (argmaxAbs (di) == 1000 && std::abs (di[1000] - 1.0f) < 1.0e-5f, "DI peak at %d = %g", argmaxAbs (di), di.empty() ? 0.0 : (double) di[1000]);
    CHECK (std::abs (wetL[1000] - 0.5f) < 1.0e-5f && std::abs (wetR[1000] - 0.5f) < 1.0e-5f, "wet %g %g", (double) wetL[1000], (double) wetR[1000]);

    // play it back: it must come out 100 samples earlier, where it was heard
    project.seek (0);
    project.play();
    GainChain mutedLive;
    mutedLive.left = mutedLive.right = 0.0f;
    const auto [l, r] = runEngine (engine, mutedLive, std::vector<float> ((size_t) fs, 0.0f));
    project.stop();
    std::printf ("  recorded click plays back at sample %d (expected 900 = 1000 - 100 latency)\n", argmaxAbs (l));
    CHECK (argmaxAbs (l) == 900 && argmaxAbs (r) == 900, "played at %d / %d", argmaxAbs (l), argmaxAbs (r));
    CHECK (std::abs (l[900] - 0.5f) < 1.0e-4f, "level %g", (double) l[900]);
    CHECK (project.lengthSamples() == (juce::int64) fs - 100, "length %lld", (long long) project.lengthSamples());

    // reopen the project from disk: the track is still there
    StudioEngine engine2;
    engine2.prepare (fs, block);
    Project again (engine2, false);
    CHECK (again.open (project.getFolder(), err), "%s", err.toRawUTF8());
    CHECK (again.session().tracks.size() == 1 && again.session().tracks[0].clips == t.clips, "reopened");
}

void testOverdubAndMixer()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    project.open (freshFolder ("gsp_rec_test2"), err);
    GainChain chain;

    // track 1: click at 1000; track 2 (overdub while track 1 plays): click at 3000
    project.record (-1, err);
    runEngine (engine, chain, impulseAt (8000, 1000));
    project.stop();
    project.seek (0);
    project.record (-1, err);
    const auto [hearL, hearR] = runEngine (engine, chain, impulseAt (8000, 3000));
    project.stop();
    CHECK (project.session().tracks.size() == 2, "tracks %d", (int) project.session().tracks.size());
    // while recording track 2 you hear track 1 plus yourself
    CHECK (std::abs (hearL[1000] - 0.5f) < 1.0e-4f && std::abs (hearL[3000] - 0.5f) < 1.0e-4f, "monitor %g %g", (double) hearL[1000], (double) hearL[3000]);

    GainChain silent;
    silent.left = silent.right = 0.0f;
    const std::vector<float> zeros (8000, 0.0f);
    auto playback = [&]
    {
        project.pushMixer();
        project.seek (0);
        project.play();
        auto out = runEngine (engine, silent, zeros);
        project.stop();
        return out;
    };

    auto& tr = project.session().tracks;
    tr[0].volumeDb = -6.0f;
    tr[1].pan = -1.0f; // hard left
    {
        const auto [l, r] = playback();
        CHECK (std::abs (l[1000] - 0.5f * 0.50119f) < 1.0e-4f && std::abs (r[1000] - 0.5f * 0.50119f) < 1.0e-4f, "-6 dB %g %g", (double) l[1000], (double) r[1000]);
        CHECK (std::abs (l[3000] - 0.5f) < 1.0e-4f && std::abs (r[3000]) < 1.0e-6f, "pan left %g %g", (double) l[3000], (double) r[3000]);
    }
    tr[1].solo = true;
    {
        const auto [l, r] = playback();
        CHECK (std::abs (l[1000]) < 1.0e-6f && std::abs (l[3000] - 0.5f) < 1.0e-4f, "solo %g %g", (double) l[1000], (double) l[3000]);
    }
    tr[1].solo = false;
    tr[1].mute = true;
    {
        const auto [l, r] = playback();
        CHECK (std::abs (l[3000]) < 1.0e-6f && std::abs (l[1000]) > 0.2f, "mute %g %g", (double) l[3000], (double) l[1000]);
    }
    tr[1].mute = false;

    // record over track 1: during the take, the old take is silent; afterwards the new one plays
    const auto oldWet = tr[0].clips[0].wetFile;
    project.seek (0);
    project.record (0, err);
    const auto [overL, overR] = runEngine (engine, chain, impulseAt (8000, 5000));
    project.stop();
    CHECK (std::abs (overL[1000]) < 1.0e-6f, "old take audible while replacing it: %g", (double) overL[1000]);
    CHECK (project.session().tracks.size() == 2 && project.session().tracks[0].clips.back().wetFile != oldWet, "replaced");
    CHECK (project.fileFor (oldWet).existsAsFile(), "old take kept on disk");
    {
        tr[0].volumeDb = 0.0f;
        const auto [l, r] = playback();
        CHECK (std::abs (l[1000]) < 1.0e-6f && std::abs (l[5000] - 0.5f) < 1.0e-4f, "new take %g %g", (double) l[1000], (double) l[5000]);
    }

    // export: same as playback, written to a 24-bit WAV
    const auto mixFile = project.getFolder().getChildFile ("mix.wav");
    float peak = 0.0f;
    CHECK (project.exportMix (mixFile, err, &peak), "%s", err.toRawUTF8());
    const auto mixL = readChannel (mixFile, 0), mixR = readChannel (mixFile, 1);
    CHECK (mixL.size() == 8000, "mix length %d", (int) mixL.size());
    CHECK (mixL.size() == 8000 && std::abs (mixL[3000] - 0.5f) < 1.0e-4f && std::abs (mixR[3000]) < 1.0e-5f && std::abs (mixL[5000] - 0.5f) < 1.0e-4f,
           "mix content");
    CHECK (std::abs (peak - 0.5f) < 1.0e-4f, "peak %g", (double) peak);

    // remove a track: the other one stays, the files stay
    const auto removedWet = tr[1].clips[0].wetFile;
    CHECK (project.removeTrack (1) && project.session().tracks.size() == 1, "remove");
    CHECK (project.fileFor (removedWet).existsAsFile(), "removed track's take kept on disk");
}

void testReamp()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    project.open (freshFolder ("gsp_rec_test3"), err);
    project.setLatencySamples (64);

    GainChain chain; // "amp A"
    project.record (-1, err);
    runEngine (engine, chain, impulseAt (12000, 2000));
    project.stop();

    // change the sound ("amp B") and re-amp the clean recording through it,
    // while somebody keeps playing the live guitar: that must not leak in
    chain.left = 0.25f;
    chain.right = -0.125f;
    CHECK (project.reamp (0, err), "%s", err.toRawUTF8());
    std::vector<float> noise (block);
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> u (-0.5f, 0.5f);
    std::vector<float> l (block), r (block);
    int blocks = 0;
    while (! engine.reachedEnd() && blocks < 5000)
    {
        for (auto& s : noise)
            s = u (rng);
        engine.process (noise.data(), l.data(), r.data(), block, chain);
        ++blocks;
    }
    project.poll();
    CHECK (engine.getState() == StudioEngine::State::stopped && blocks < 5000, "re-amp stops by itself after the DI + 3 s (%d blocks)", blocks);
    const auto& t = project.session().tracks[0];
    CHECK (t.clips[0].wetFile.contains ("reamp"), "track now uses the re-amped take: %s", t.clips[0].wetFile.toRawUTF8());

    // a re-amp stopped half way is thrown away: the track keeps the finished re-amp
    const auto keptWet = t.clips[0].wetFile;
    CHECK (project.reamp (0, err), "%s", err.toRawUTF8());
    runEngine (engine, chain, std::vector<float> (4096, 0.0f));
    project.stop();
    CHECK (project.session().tracks[0].clips[0].wetFile == keptWet, "cancelled re-amp replaced the track");

    GainChain silent;
    silent.left = silent.right = 0.0f;
    project.seek (0);
    project.play();
    const auto [pl, pr] = runEngine (engine, silent, std::vector<float> (16000, 0.0f));
    project.stop();
    // same place as before (2000 - 64), new sound, nothing from the live noise
    std::printf ("  re-amped click at %d, L %.4f R %.4f\n", argmaxAbs (pl), (double) pl[1936], (double) pr[1936]);
    CHECK (argmaxAbs (pl) == 1936, "position %d", argmaxAbs (pl));
    CHECK (std::abs (pl[1936] - 0.25f) < 1.0e-4f && std::abs (pr[1936] + 0.125f) < 1.0e-4f, "new sound %g %g", (double) pl[1936], (double) pr[1936]);
    double leak = 0.0;
    for (size_t i = 0; i < pl.size(); ++i)
        if (i != 1936)
            leak = std::max (leak, (double) std::abs (pl[i]));
    CHECK (leak < 1.0e-5, "live guitar leaked into the re-amp: %g", leak);
}

void testClickAndReference()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    project.open (freshFolder ("gsp_rec_test4"), err);

    // reference music at 44.1 kHz with a click at exactly 1.0 s
    const auto refFile = project.getFolder().getChildFile ("ref44.wav");
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (refFile);
        juce::WavAudioFormat wav;
        auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (24));
        juce::AudioBuffer<float> b (2, 88200);
        b.clear();
        b.setSample (0, 44100, 0.8f);
        b.setSample (1, 44100, 0.8f);
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    CHECK (project.setBacking (refFile, err), "%s", err.toRawUTF8());
    project.session().backingVolumeDb = 0.0f;
    project.pushMixer();

    GainChain silent;
    silent.left = silent.right = 0.0f;
    project.seek (0);
    project.play();
    const auto [l, r] = runEngine (engine, silent, std::vector<float> (96000, 0.0f));
    project.stop();
    std::printf ("  44.1 kHz reference: click at 1 s lands on sample %d at 48 kHz\n", argmaxAbs (l));
    CHECK (std::abs (argmaxAbs (l) - 48000) <= 2, "reference timing %d", argmaxAbs (l));

    project.session().backingMute = true;
    project.session().clickOn = true;
    project.pushMixer();
    engine.bpm = 120.0; // one beat = 24000 samples
    project.seek (0);
    project.play();
    const auto [cl, cr] = runEngine (engine, silent, std::vector<float> (96000, 0.0f));
    project.stop();
    auto energy = [&] (int from, int to) { return rms (cl, (size_t) from, (size_t) to); };
    CHECK (energy (24000, 24000 + 1400) > 0.01 && energy (48000, 48000 + 1400) > 0.01, "click on the beats");
    CHECK (energy (2000, 22000) < 1.0e-6 && energy (26000, 46000) < 1.0e-6, "silence between clicks (%g)", energy (2000, 22000));
    CHECK (energy (0, 1400) > energy (24000, 25400), "bar downbeat is louder");
    // the click is for you only: it is not in the exported mix
    project.session().backingMute = false;
    project.pushMixer();
    const auto mix = project.getFolder().getChildFile ("mix.wav");
    CHECK (project.exportMix (mix, err), "%s", err.toRawUTF8());
    const auto m = readChannel (mix, 0);
    CHECK (m.size() == 96000 && rms (m, 0, 40000) < 1.0e-6, "no click in export");
}

void testBufferedPlayback()
{
    // the app reads ahead on a background thread: same result as direct reading
    StudioEngine engine;
    engine.prepare (fs, block);
    juce::String err;
    const auto folder = freshFolder ("gsp_rec_test5");
    {
        Project direct (engine, false);
        direct.open (folder, err);
        GainChain chain;
        direct.record (-1, err);
        runEngine (engine, chain, impulseAt ((int) fs, 30000));
        direct.stop();
    }
    Project project (engine, true);
    CHECK (project.open (folder, err), "%s", err.toRawUTF8());
    GainChain silent;
    silent.left = silent.right = 0.0f;
    project.seek (20000); // start in the middle
    project.play();
    // pace the blocks like a real audio callback (256 samples = 5.3 ms)
    std::vector<float> l (24000), r (24000), zeros (block, 0.0f);
    for (int s = 0; s < 24000; s += block)
    {
        const int n = std::min (block, 24000 - s);
        engine.process (zeros.data(), l.data() + s, r.data() + s, n, silent);
        juce::Thread::sleep (5);
    }
    project.stop();
    CHECK (argmaxAbs (l) == 10000 && std::abs (l[10000] - 0.5f) < 1.0e-4f, "buffered playback from 20000: peak at %d", argmaxAbs (l));
}

void testSessionJson()
{
    gsp::studio::SessionInfo s;
    gsp::studio::TrackInfo t;
    t.name = "Solo";
    gsp::studio::Clip c;
    c.diFile = "Takes/Take001_DI.wav";
    c.wetFile = "Takes/Take002_reamp.wav";
    c.diStart = -0.002;
    c.wetStart = 0.0;
    c.srcIn = 0.5;
    c.srcOut = 2.25;
    c.offset = 1.0;
    t.clips.push_back (c);
    t.volumeDb = -3.5f;
    t.pan = 0.25f;
    t.solo = true;
    s.tracks.push_back (t);
    s.backingFile = "/musica.mp3";
    s.clickOn = true;
    s.nextTake = 7;
    const auto back = gsp::studio::SessionInfo::fromVar (juce::JSON::parse (juce::JSON::toString (s.toVar())));
    CHECK (back.tracks.size() == 1 && back.tracks[0].name == "Solo" && back.tracks[0].clips == t.clips
               && std::abs (back.tracks[0].clips[0].diStart + 0.002) < 1e-9 && std::abs (back.tracks[0].volumeDb + 3.5f) < 1e-6f
               && back.tracks[0].solo && ! back.tracks[0].mute && back.backingFile == "/musica.mp3" && back.clickOn && back.nextTake == 7,
           "round trip");
}


void testLiveSoundUnchanged()
{
    // the live guitar through the studio engine must sound exactly like the chain alone
    gsp::SignalChain direct, viaStudio;
    direct.prepare (fs, block);
    viaStudio.prepare (fs, block);
    direct.ampSource = viaStudio.ampSource = (int) gsp::SignalChain::sourceAmpModel;
    struct Adapter final : StudioEngine::Chain
    {
        gsp::SignalChain& c;
        explicit Adapter (gsp::SignalChain& x) : c (x) {}
        void run (const float* in, float* l, float* r, int n) noexcept override { float* o[] = { l, r }; c.process (in, o, 2, n); }
    } adapter (viaStudio);
    StudioEngine engine;
    engine.prepare (fs, block);
    const auto in = guitarLikeSignal ((int) fs, fs);
    std::vector<float> dl (in.size()), dr (in.size());
    for (size_t s = 0; s < in.size(); s += block)
    {
        float* o[] = { dl.data() + s, dr.data() + s };
        direct.process (in.data() + s, o, 2, (int) std::min ((size_t) block, in.size() - s));
    }
    const auto [sl, sr] = runEngine (engine, adapter, in);
    double maxDiff = 0.0;
    for (size_t i = 0; i < in.size(); ++i)
        maxDiff = std::max (maxDiff, (double) std::abs (dl[i] - sl[i]) + std::abs (dr[i] - sr[i]));
    std::printf ("  live sound: chain alone rms %.4f, through the studio rms %.4f, largest difference %g\n", rms (dl), rms (sl), maxDiff);
    CHECK (maxDiff < 1.0e-6 && rms (dl) > 0.01, "studio changes the live sound (%g)", maxDiff);
}

// how long after the guitar note starts does the sound come out of the chain?
void testChainAddsNoDelay()
{
    for (int pedalsOn = 0; pedalsOn < 2; ++pedalsOn)
    {
        gsp::SignalChain chain;
        chain.prepare (fs, block);
        chain.ampSource = (int) gsp::SignalChain::sourceAmpModel;
        chain.gateEnabled = false;
        auto& board = chain.getPedalboard();
        for (int i = 0; i < board.size(); ++i)
            board.pedal (i).enabled = pedalsOn == 1;
        const int start = 4000;
        std::vector<float> in (24000, 0.0f);
        for (int i = start; i < (int) in.size(); ++i)
            in[(size_t) i] = 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 110.0 * (i - start) / fs);
        std::vector<float> l (in.size()), r (in.size());
        for (size_t s0 = 0; s0 < in.size(); s0 += block)
        {
            float* o[] = { l.data() + s0, r.data() + s0 };
            chain.process (in.data() + s0, o, 2, (int) std::min ((size_t) block, in.size() - s0));
        }
        float peak = 0.0f;
        for (float v : l) peak = std::max (peak, std::abs (v));
        int onset = -1;
        for (int i = 0; i < (int) l.size(); ++i)
            if (std::abs (l[(size_t) i]) > 0.02f * peak) { onset = i; break; }
        const double ms = 1000.0 * (onset - start) / fs;
        std::printf ("  pedals %s: sound comes out %.2f ms after the note (%d samples)\n", pedalsOn ? "all on" : "off", ms, onset - start);
        CHECK (onset >= start && ms < 1.0, "chain delay %.2f ms", ms);
    }
}

// play the project with a silent live input and return where the loudest sample of the
// left channel is and how loud it is
std::pair<int, float> playPeak (StudioEngine& engine, Project& project, int length)
{
    GainChain silent;
    silent.left = silent.right = 0.0f;
    project.seek (0);
    project.play();
    const auto [l, r] = runEngine (engine, silent, std::vector<float> ((size_t) length, 0.0f));
    project.stop();
    const int at = argmaxAbs (l);
    return { at, l[(size_t) at] };
}

std::vector<float> playPeak2 (StudioEngine& engine, Project& project, int length)
{
    GainChain silent;
    silent.left = silent.right = 0.0f;
    project.seek (0);
    project.play();
    auto [l, r] = runEngine (engine, silent, std::vector<float> ((size_t) length, 0.0f));
    project.stop();
    return l;
}

void testTakesAndTone()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    const auto dir = freshFolder ("gsp_rec_takes");
    project.open (dir, err);

    // the app hands over its whole board; here a stand-in "tone" that names the sound
    juce::String toneName = "Clean";
    project.toneProvider = [&]
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", toneName);
        return juce::var (o);
    };

    GainChain chain;
    chain.left = chain.right = 0.5f;
    CHECK (project.record (-1, err), "%s", err.toRawUTF8());
    runEngine (engine, chain, impulseAt (8000, 1000));
    project.stop();
    {
        const auto& t = project.session().tracks[0];
        CHECK (t.tone["name"].toString() == "Clean", "take 1 keeps its tone (%s)", t.tone["name"].toString().toRawUTF8());
        CHECK (t.takeLabel.startsWith (juce::String::fromUTF8 ("Gravação")) && t.history.empty(), "label '%s'", t.takeLabel.toRawUTF8());
    }

    // record over track 1 with another sound: the first take goes to the history
    toneName = "Lead";
    chain.left = chain.right = 0.25f;
    project.seek (0);
    CHECK (project.record (0, err), "%s", err.toRawUTF8());
    runEngine (engine, chain, impulseAt (8000, 3000));
    project.stop();
    {
        const auto& t = project.session().tracks[0];
        CHECK (t.history.size() == 1 && t.history[0].tone["name"].toString() == "Clean", "first take in history");
        CHECK (t.tone["name"].toString() == "Lead", "current take has the new tone");
        if (t.history.size() == 1)
            CHECK (project.fileFor (t.history[0].clips[0].wetFile).existsAsFile() && project.fileFor (t.history[0].clips[0].diFile).existsAsFile(), "old files kept");
    }
    auto [at2, v2] = playPeak (engine, project, 10000);
    CHECK (at2 == 3000 && std::abs (v2 - 0.25f) < 1.0e-4f, "plays take 2: %d %g", at2, (double) v2);

    // re-amp: the second take goes to the history too, the re-amp gets the sound in use
    toneName = "Crunch";
    chain.left = chain.right = 0.125f;
    CHECK (project.reamp (0, err), "%s", err.toRawUTF8());
    std::vector<float> l (block), r (block), z (block, 0.0f);
    for (int b = 0; b < 5000 && ! engine.reachedEnd(); ++b)
        engine.process (z.data(), l.data(), r.data(), block, chain);
    project.poll();
    {
        const auto& t = project.session().tracks[0];
        CHECK (t.history.size() == 2 && t.tone["name"].toString() == "Crunch" && t.takeLabel.startsWith ("Reamp"),
               "reamp is a new take (%d in history, %s)", (int) t.history.size(), t.takeLabel.toRawUTF8());
    }

    // go back to the very first take: it plays again, the re-amp stays in the list
    CHECK (project.useTake (0, 0), "useTake");
    {
        const auto& t = project.session().tracks[0];
        CHECK (t.tone["name"].toString() == "Clean" && t.history.size() == 2, "first take back");
        CHECK (! t.history.empty() && t.history.back().tone["name"].toString() == "Crunch", "re-amp went to the history");
    }
    auto [at1, v1] = playPeak (engine, project, 10000);
    CHECK (at1 == 1000 && std::abs (v1 - 0.5f) < 1.0e-4f, "plays take 1 again: %d %g", at1, (double) v1);
    CHECK (! project.useTake (0, 5) && ! project.useTake (3, 0), "bad indices refused");

    // all of it survives closing and reopening
    project.close();
    CHECK (! project.isOpen(), "closed");
    CHECK (project.open (dir, err), "%s", err.toRawUTF8());
    {
        const auto& t = project.session().tracks[0];
        CHECK (t.tone["name"].toString() == "Clean" && t.history.size() == 2, "reopened: %d takes", (int) t.history.size());
        if (t.history.size() == 2)
            CHECK (t.history[0].tone["name"].toString() == "Lead" && t.history[1].clips[0].wetFile.contains ("reamp"), "history order");
    }
    auto [at1b, v1b] = playPeak (engine, project, 10000);
    CHECK (at1b == 1000, "reopened plays take 1 (%d)", at1b);
}

// sample positions where the left channel has a click (above 0.1)
std::vector<int> clicks (const std::vector<float>& l)
{
    std::vector<int> at;
    for (int i = 0; i < (int) l.size(); ++i)
        if (std::abs (l[(size_t) i]) > 0.1f && (at.empty() || i - at.back() > 50))
            at.push_back (i);
    return at;
}

std::string str (const std::vector<int>& v)
{
    std::string s;
    for (int x : v) s += std::to_string (x) + " ";
    return s;
}

std::vector<float> clicksAt (int n, std::initializer_list<int> at)
{
    std::vector<float> x ((size_t) n, 0.0f);
    for (int a : at) x[(size_t) a] = 1.0f;
    return x;
}

void testClipEditing()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    project.open (freshFolder ("gsp_rec_edit"), err);
    GainChain chain;
    project.record (-1, err);
    runEngine (engine, chain, clicksAt (8000, { 1000, 3000, 5000, 7000 }));
    project.stop();
    auto play = [&] (int n = 12000) { return clicks (playPeak2 (engine, project, n)); };
    auto clipsOf = [&]() -> const std::vector<gsp::studio::Clip>& { return project.session().tracks[0].clips; };
    const double S = 1.0 / fs; // one sample in seconds

    CHECK (str (play()) == "1000 3000 5000 7000 ", "recorded: %s", str (play()).c_str());
    CHECK (project.splitClip (0, 4000 * S) && clipsOf().size() == 2, "split");
    CHECK (str (play()) == "1000 3000 5000 7000 ", "split plays the same: %s", str (play()).c_str());

    CHECK (project.moveClip (0, 1, 6000 * S), "move");
    CHECK (str (play()) == "1000 3000 7000 9000 ", "second half moved by 2000: %s", str (play()).c_str());

    CHECK (project.trimClip (0, 0, 2000 * S, 4000 * S), "trim");
    CHECK (str (play()) == "3000 7000 9000 ", "first clip trimmed: %s", str (play()).c_str());
    const auto [lo, hi] = project.clipLimits (0, 0);
    CHECK (std::abs (lo) < 1e-9 && std::abs (hi * fs - 8000.0) < 1.0, "a clip can grow back to its whole take: %g..%g", lo * fs, hi * fs);

    CHECK (project.deleteClip (0, 1), "delete");
    CHECK (str (play()) == "3000 ", "deleted: %s", str (play()).c_str());

    CHECK (project.undo() && project.undo() && str (play()) == "1000 3000 7000 9000 ", "undo twice: %s", str (play()).c_str());
    CHECK (project.redo() && str (play()) == "3000 7000 9000 ", "redo: %s", str (play()).c_str());
    CHECK (project.undo(), "undo the redo");

    // moving a clip over another one puts it on top: the one below is cut where they overlap
    CHECK (project.moveClip (0, 1, 2000 * S), "move over");
    CHECK (clipsOf().size() == 2 && std::abs (clipsOf()[0].end() * fs - 2000.0) < 0.5, "clip below cut at 2000 (%g)", clipsOf()[0].end() * fs);
    CHECK (str (play()) == "1000 3000 5000 ", "on top: %s", str (play()).c_str());

    // reopening keeps every edit
    const auto folder = project.getFolder();
    project.close();
    CHECK (project.open (folder, err), "%s", err.toRawUTF8());
    CHECK (project.session().tracks.size() == 1 && project.session().tracks[0].clips.size() == 2 && str (play()) == "1000 3000 5000 ", "reopened: %s", str (play()).c_str());
    CHECK (! project.canUndo(), "undo history starts fresh after opening");
}

void testPunchIn()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    project.open (freshFolder ("gsp_rec_punch"), err);
    project.setLatencySamples (40);
    GainChain chain;
    project.record (-1, err);
    runEngine (engine, chain, clicksAt (9000, { 1000, 3000, 5000, 7000 }));
    project.stop();
    // the take was latency compensated: clicks 40 samples earlier
    CHECK (str (clicks (playPeak2 (engine, project, 10000))) == "960 2960 4960 6960 ", "first take: %s",
           str (clicks (playPeak2 (engine, project, 10000))).c_str());

    // punch in at 4000 with 2000 samples of pre-roll, play a new note at 4500, stop at 6000
    project.preRollSeconds = 2000.0 / fs;
    project.seek (4000);
    CHECK (project.record (0, err), "%s", err.toRawUTF8());
    CHECK (engine.getPosition() == 2000, "pre-roll starts at %d", (int) engine.getPosition());
    chain.left = chain.right = 0.25f;
    const auto [l, r] = runEngine (engine, chain, clicksAt (4000, { 2540 })); // timeline 4540 played, 4500 after latency
    project.stop();
    // during the pre-roll the old take is heard (its click at 2960 -> index 960 of this run)
    CHECK (std::abs (l[960]) > 0.4f, "old take audible in the pre-roll: %g", (double) l[960]);
    const auto& t = project.session().tracks[0];
    std::printf ("  punch-in: %d clips:", (int) t.clips.size());
    for (const auto& c : t.clips) std::printf (" [%.0f..%.0f)", c.start() * fs, c.end() * fs);
    std::printf ("\n");
    CHECK (t.clips.size() == 3 && t.history.size() == 1, "old / new / old, version kept in Takes");
    const auto after = playPeak2 (engine, project, 10000);
    CHECK (str (clicks (after)) == "960 2960 4500 6960 ", "punched: %s", str (clicks (after)).c_str());
    CHECK (std::abs (after[4500] - 0.25f) < 1e-3f, "new note at its level %g", (double) after[4500]);
    // the replaced stretch is [punch - latency, stop - latency)
    CHECK (std::abs (t.clips[1].start() * fs - 3960.0) < 0.5 && std::abs (t.clips[1].end() * fs - 5960.0) < 0.5,
           "new clip %g..%g", t.clips[1].start() * fs, t.clips[1].end() * fs);

    // stopping during the pre-roll records nothing and changes nothing
    project.seek (8000);
    project.record (0, err);
    runEngine (engine, chain, std::vector<float> (1000, 0.0f));
    project.stop();
    CHECK (project.session().tracks[0].clips.size() == 3, "stopped in the pre-roll: no change");

    // re-amp of an edited track keeps every clip in place, with the new sound
    project.setLatencySamples (0);
    CHECK (project.moveClip (0, 2, 8000.0 / fs), "move the last clip (its note 6960 -> 9000)");
    chain.left = chain.right = 0.125f;
    CHECK (project.reamp (0, err), "%s", err.toRawUTF8());
    std::vector<float> rl (block), rr (block), z (block, 0.0f);
    for (int b = 0; b < 5000 && ! engine.reachedEnd(); ++b)
        engine.process (z.data(), rl.data(), rr.data(), block, chain);
    project.poll();
    const auto re = playPeak2 (engine, project, 12000);
    CHECK (str (clicks (re)) == "960 2960 4500 9000 ", "re-amped edit: %s", str (clicks (re)).c_str());
    // the DI is 1.0 for every note now: all at the new level
    CHECK (std::abs (re[960] - 0.125f) < 1e-3f && std::abs (re[4500] - 0.125f) < 1e-3f, "new sound %g %g", (double) re[960], (double) re[4500]);
}

void testOldSessionStillOpens()
{
    // a project saved by version 0.4 (one take per track) opens as one clip
    auto dir = freshFolder ("gsp_rec_v1");
    dir.getChildFile ("Takes").createDirectory();
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (dir.getChildFile ("Takes/Take001_som.wav"));
        juce::WavAudioFormat wav;
        auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (fs).withNumChannels (2).withBitsPerSample (24));
        juce::AudioBuffer<float> b (2, 4800);
        b.clear();
        b.setSample (0, 100, 0.5f);
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    dir.getChildFile ("session.json").replaceWithText (R"({"format":"guitar-studio-pro-session","version":1,"nextTake":3,
        "tracks":[{"name":"Base","di":"Takes/Take001_DI.wav","wet":"Takes/Take001_som.wav","diStart":0.5,"wetStart":0.5,
                   "history":[{"di":"a.wav","wet":"b.wav","diStart":0,"wetStart":0,"label":"velho"}]}]})");
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    CHECK (project.open (dir, err), "%s", err.toRawUTF8());
    const auto& t = project.session().tracks[0];
    CHECK (t.clips.size() == 1 && std::abs (t.clips[0].start() - 0.5) < 1e-9 && std::abs (t.clips[0].end() - 0.6) < 1e-6,
           "one clip 0.5..0.6 s (%g..%g)", t.clips.empty() ? -1.0 : t.clips[0].start(), t.clips.empty() ? -1.0 : t.clips[0].end());
    CHECK (t.history.size() == 1 && t.history[0].label == "velho", "history kept");
    CHECK (str (clicks (playPeak2 (engine, project, 30000))) == "24100 ", "plays at 0.5 s");
}

// stereo test tone: silence, then a sine from `onset` seconds on (right channel at half level)
juce::File writeTone (const juce::File& f, double rate, double seconds, double hz, double onset)
{
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (f);
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
    const int n = (int) (rate * seconds);
    juce::AudioBuffer<float> b (2, n);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / rate;
        const float v = t < onset ? 0.0f : (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * hz * (t - onset)));
        b.setSample (0, i, v);
        b.setSample (1, i, v * 0.5f);
    }
    w->writeFromAudioSampleBuffer (b, 0, n);
    return f;
}

// frequency from rising zero crossings in [from, to)
double measureHz (const std::vector<float>& x, double rate, int from, int to)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = juce::jmax (1, from); i < juce::jmin ((int) x.size(), to); ++i)
        if (x[(size_t) i - 1] < 0.0f && x[(size_t) i] >= 0.0f)
        {
            const double at = i - 1 + x[(size_t) i - 1] / (x[(size_t) i - 1] - x[(size_t) i]);
            if (first < 0.0) first = at; else ++count;
            last = at;
        }
    return count > 0 ? rate * count / (last - first) : 0.0;
}

void testTranspose()
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto dir = freshFolder ("gsp_transpose");
    dir.createDirectory();
    const double rate = 44100.0;
    const auto in = writeTone (dir.getChildFile ("a440.wav"), rate, 4.0, 440.0, 1.0);
    for (int st : { 2, -1, 7, -12, 12 })
    {
        const auto out = dir.getChildFile ("t" + juce::String (st) + ".wav");
        juce::String err;
        double lastProgress = 0.0;
        CHECK (gsp::studio::renderTransposed (in, out, st, formats, err, [&] (double p) { lastProgress = p; return true; }), "%s", err.toRawUTF8());
        double outRate = 0.0;
        const auto l = readChannel (out, 0, &outRate), r = readChannel (out, 1);
        CHECK (outRate == rate && l.size() == (size_t) (4.0 * rate), "same rate and length: %g Hz, %d samples", outRate, (int) l.size());
        if (l.size() != (size_t) (4.0 * rate))
            continue;
        const double expected = 440.0 * std::pow (2.0, st / 12.0);
        const double hz = measureHz (l, outRate, (int) (1.5 * rate), (int) (3.5 * rate));
        const double cents = 1200.0 * std::log2 (hz / expected);
        int onset = 0;
        while (onset < (int) l.size() && std::abs (l[(size_t) onset]) < 0.25f)
            ++onset;
        float peakL = 0.0f, peakR = 0.0f;
        for (int i = (int) (1.5 * rate); i < (int) (3.5 * rate); ++i)
        {
            peakL = juce::jmax (peakL, std::abs (l[(size_t) i]));
            peakR = juce::jmax (peakR, std::abs (r[(size_t) i]));
        }
        std::printf ("  %+d semitones: %.2f Hz (expected %.2f, %+.1f cents), onset %.1f ms from 1 s, level L %.2f R %.2f\n", st, hz, expected, cents,
                     (onset - rate) / rate * 1000.0, (double) peakL, (double) peakR);
        CHECK (std::abs (cents) < 5.0, "pitch %+.1f cents off", cents);
        CHECK (std::abs (onset - rate) / rate < 0.03, "tempo and position kept: onset %.1f ms off", (onset - rate) / rate * 1000.0);
        CHECK (peakL > 0.4f && peakL < 0.6f && peakR > 0.18f && peakR < 0.32f, "level and stereo kept: %g %g", (double) peakL, (double) peakR);
        CHECK (lastProgress > 0.99, "progress reaches 100%%");
    }
    {
        // MP3 (most music people have): 3 s, A440 from 1 s on
        const juce::File mp3 (juce::String (GSP_TEST_DATA) + "/a440.mp3");
        const auto out = dir.getChildFile ("mp3.wav");
        juce::String err;
        CHECK (gsp::studio::renderTransposed (mp3, out, 3, formats, err), "mp3: %s", err.toRawUTF8());
        double outRate = 0.0;
        const auto l = readChannel (out, 0, &outRate);
        const double hz = measureHz (l, outRate, (int) (1.5 * outRate), (int) (2.8 * outRate));
        std::printf ("  MP3 +3 semitones: %.2f Hz (expected 523.25), %.2f s\n", hz, l.size() / juce::jmax (1.0, outRate));
        CHECK (std::abs (1200.0 * std::log2 (hz / 523.25)) < 5.0, "mp3 transposed: %.2f Hz", hz);
    }
    {
        juce::String err;
        const auto out = dir.getChildFile ("cancel.wav");
        CHECK (! gsp::studio::renderTransposed (in, out, 3, formats, err, [] (double) { return false; }) && ! out.exists(),
               "cancelling leaves no file");
        CHECK (! gsp::studio::renderTransposed (dir.getChildFile ("nao_existe.wav"), out, 3, formats, err) && err.isNotEmpty(), "missing file: clear error");
    }

    // in a project: the reference plays in the new key, saved with the project
    StudioEngine engine;
    engine.prepare (48000.0, block);
    Project project (engine, false);
    juce::String err;
    project.open (dir.getChildFile ("proj"), err);
    CHECK (project.setBacking (in, err), "%s", err.toRawUTF8());
    CHECK (! project.setBackingTranspose (2, err), "not rendered yet: refused");
    CHECK (gsp::studio::renderTransposed (in, project.transposedFileFor (2), 2, formats, err), "%s", err.toRawUTF8());
    CHECK (project.setBackingTranspose (2, err), "%s", err.toRawUTF8());
    auto hzPlayed = [&]
    {
        GainChain silent;
        silent.left = silent.right = 0.0f;
        project.seek (0);
        project.play();
        auto [l, r] = runEngine (engine, silent, std::vector<float> ((size_t) (48000 * 3), 0.0f));
        project.stop();
        return measureHz (l, 48000.0, 72000, 140000);
    };
    const double played = hzPlayed();
    CHECK (std::abs (1200.0 * std::log2 (played / 493.88)) < 5.0, "plays transposed: %.2f Hz", played);
    const auto folder = project.getFolder();
    project.close();
    project.open (folder, err);
    CHECK (project.session().backingTranspose == 2 && std::abs (hzPlayed() - played) < 0.5, "reopened in the new key");
    CHECK (project.setBackingTranspose (0, err) && std::abs (hzPlayed() - 440.0) < 1.0, "back to the original key");
    CHECK (gsp::studio::describeSemitones (2) == "+2 (1 tom acima)" && gsp::studio::describeSemitones (-1) == juce::String::fromUTF8 ("-1 (meio tom abaixo)")
               && gsp::studio::describeSemitones (5) == "+5 (2 tons e meio acima)" && gsp::studio::describeSemitones (3) == "+3 (1 tom e meio acima)",
           "names: %s / %s", gsp::studio::describeSemitones (5).toRawUTF8(), gsp::studio::describeSemitones (3).toRawUTF8());
}

juce::AudioBuffer<float> sineBuffer (double fs, double seconds, double hz, double peakDb, double phase = 0.0)
{
    juce::AudioBuffer<float> b (2, (int) (fs * seconds));
    const double a = std::pow (10.0, peakDb / 20.0);
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const float v = (float) (a * std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / fs + phase));
        b.setSample (0, i, v);
        b.setSample (1, i, v);
    }
    return b;
}

// a guitar-ish mix: plucked notes with harmonics, some loud accents, a quiet intro
juce::AudioBuffer<float> fakeMix (double fs, double seconds, double levelDb, unsigned seed)
{
    juce::AudioBuffer<float> b (2, (int) (fs * seconds));
    b.clear();
    juce::Random rnd ((juce::int64) seed);
    const double notes[] = { 82.4, 110.0, 146.8, 196.0, 246.9, 329.6 };
    for (double t = 0.0; t < seconds - 0.1; t += 0.25)
    {
        const double f = notes[rnd.nextInt (6)] * (rnd.nextBool() ? 1.0 : 2.0);
        const double amp = (t < 4.0 ? 0.15 : 0.5) * (rnd.nextInt (8) == 0 ? 2.0 : 1.0);
        const int start = (int) (t * fs);
        const float pan = rnd.nextFloat();
        for (int i = start; i < b.getNumSamples(); ++i)
        {
            const double tt = (i - start) / fs;
            const double env = std::exp (-tt * 3.0);
            if (env < 1e-3) break;
            double v = 0.0;
            for (int h = 1; h <= 6; ++h)
                v += std::sin (2.0 * juce::MathConstants<double>::pi * f * h * tt) / h;
            v *= amp * env;
            b.addSample (0, i, (float) v * (1.0f - pan * 0.5f));
            b.addSample (1, i, (float) v * (0.5f + pan * 0.5f));
        }
    }
    b.applyGain ((float) std::pow (10.0, (levelDb - gsp::studio::measureLufs (b, fs)) / 20.0));
    return b;
}

void testMastering()
{
    using namespace gsp::studio;
    const double fs = 48000.0;
    // EBU Tech 3341 test signals
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        const double l = measureLufs (sineBuffer (rate, 20.0, 1000.0, -23.0), rate);
        CHECK (std::abs (l + 23.0) < 0.1, "1 kHz at -23 dBFS reads -23 LUFS at %g Hz: %.2f", rate, l);
    }
    {
        auto quiet = sineBuffer (fs, 10.0, 1000.0, -36.0), loud = sineBuffer (fs, 60.0, 1000.0, -23.0);
        juce::AudioBuffer<float> b (2, quiet.getNumSamples() * 2 + loud.getNumSamples());
        for (int ch = 0; ch < 2; ++ch)
        {
            b.copyFrom (ch, 0, quiet, ch, 0, quiet.getNumSamples());
            b.copyFrom (ch, quiet.getNumSamples(), loud, ch, 0, loud.getNumSamples());
            b.copyFrom (ch, quiet.getNumSamples() + loud.getNumSamples(), quiet, ch, 0, quiet.getNumSamples());
        }
        const double l = measureLufs (b, fs);
        CHECK (std::abs (l + 23.0) < 0.1, "relative gate (EBU 3341 case 3): %.2f", l);
        juce::AudioBuffer<float> silent (2, 48000);
        silent.clear();
        CHECK (measureLufs (silent, fs) <= -70.0, "silence");
        // samples at +-0.707, the wave between them reaches 1.0
        const double tp = measureTruePeakDb (sineBuffer (fs, 1.0, fs / 4.0, 0.0, juce::MathConstants<double>::pi / 4.0), fs);
        CHECK (std::abs (tp) < 0.2, "true peak between samples: %.2f dBTP (samples at -3 dB)", tp);
        std::printf ("  meter: EBU 3341 sine and gate within 0.1 LU, inter-sample peak %.2f dBTP\n", tp);
    }

    const MasterSettings settings;
    struct Case { const char* name; double level; double seconds; };
    for (const auto& c : { Case { "quiet mix (-28 LUFS)", -28.0, 30.0 }, Case { "loud mix (-9 LUFS)", -9.0, 30.0 }, Case { "normal mix (-18 LUFS)", -18.0, 30.0 } })
    {
        auto b = fakeMix (fs, c.seconds, c.level, 7);
        const int n = b.getNumSamples();
        MasterReport r;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        CHECK (masterMix (b, fs, settings, r), "mastered");
        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("  %s: %.1f LUFS %.1f dBTP -> %.1f LUFS %.2f dBTP (glue %.1f dB, limiter %.1f dB) in %.0f ms for %.0f s\n", c.name,
                     r.inputLufs, r.inputTruePeakDb, r.outputLufs, r.outputTruePeakDb, r.compressionDb, r.limitingDb, ms, c.seconds);
        CHECK (b.getNumSamples() == n, "same length");
        CHECK (r.reachedTarget && std::abs (measureLufs (b, fs) + 14.0) < 0.2, "-14 LUFS: %.2f", measureLufs (b, fs));
        CHECK (measureTruePeakDb (b, fs) <= -0.98, "true peak under -1 dBTP: %.2f", measureTruePeakDb (b, fs));
        CHECK (r.compressionDb > 0.5 && r.compressionDb <= 4.0, "gentle glue: %.1f dB", r.compressionDb);
        // the quiet intro stays quieter than the rest (dynamics kept)
        juce::AudioBuffer<float> intro (2, (int) (3.5 * fs)), rest (2, (int) (20 * fs));
        for (int ch = 0; ch < 2; ++ch)
        {
            intro.copyFrom (ch, 0, b, ch, 0, intro.getNumSamples());
            rest.copyFrom (ch, 0, b, ch, (int) (6 * fs), rest.getNumSamples());
        }
        const double gap = measureLufs (rest, fs) - measureLufs (intro, fs);
        CHECK (gap > 6.0, "intro still %.1f LU quieter (was about 10)", gap);
    }
    {
        // a few clicks in silence can't reach -14 without squashing: stops at the limit, peaks still safe
        juce::AudioBuffer<float> b (2, (int) (fs * 10));
        b.clear();
        for (int k = 1; k < 10; ++k)
            for (int i = 0; i < 480; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    b.setSample (ch, k * 48000 + i, 0.3f * std::sin (i * 0.3f) * std::exp (-i / 100.0f));
        MasterReport r;
        CHECK (masterMix (b, fs, settings, r), "mastered");
        std::printf ("  clicks only: %.1f -> %.1f LUFS, limiter %.1f dB, %.2f dBTP\n", r.inputLufs, r.outputLufs, r.limitingDb, r.outputTruePeakDb);
        CHECK (! r.reachedTarget && r.limitingDb <= settings.maxLimitingDb + 0.1 && measureTruePeakDb (b, fs) <= -0.98,
               "too dynamic: target not forced (%.1f dB limiting)", r.limitingDb);
        juce::AudioBuffer<float> silent (2, 48000);
        silent.clear();
        CHECK (! masterMix (silent, fs, settings, r), "silence is left alone");
    }
    {
        // exporting a project with mastering on
        StudioEngine engine;
        engine.prepare (fs, block);
        Project project (engine, false);
        juce::String err;
        project.open (freshFolder ("gsp_master_export"), err);
        GainChain chain;
        chain.left = chain.right = 1.0f;
        const auto take = fakeMix (fs, 12.0, -24.0, 3);
        project.record (-1, err);
        runEngine (engine, chain, std::vector<float> (take.getReadPointer (0), take.getReadPointer (0) + take.getNumSamples()));
        project.stop();
        const auto plain = project.getFolder().getChildFile ("plain.wav"), mastered = project.getFolder().getChildFile ("master.wav");
        float peak = 0.0f;
        MasterReport r;
        CHECK (project.exportMix (plain, err, &peak), "%s", err.toRawUTF8());
        CHECK (project.exportMix (mastered, err, &peak, &settings, &r), "%s", err.toRawUTF8());
        auto load = [] (const juce::File& f)
        {
            const auto l = readChannel (f, 0), rr = readChannel (f, 1);
            juce::AudioBuffer<float> b (2, (int) l.size());
            b.copyFrom (0, 0, l.data(), (int) l.size());
            b.copyFrom (1, 0, rr.data(), (int) rr.size());
            return b;
        };
        const auto a = load (plain), m = load (mastered);
        std::printf ("  export: plain %.1f LUFS, mastered %.1f LUFS %.2f dBTP\n", measureLufs (a, fs), measureLufs (m, fs), measureTruePeakDb (m, fs));
        CHECK (a.getNumSamples() == m.getNumSamples(), "same length");
        CHECK (measureLufs (a, fs) < -25.0, "plain export left as it was (quiet take)");
        CHECK (std::abs (measureLufs (m, fs) + 14.0) < 0.2 && measureTruePeakDb (m, fs) <= -0.98, "mastered export");
    }
}

void testRenameAndTrash()
{
    StudioEngine engine;
    engine.prepare (fs, block);
    Project project (engine, false);
    juce::String err;
    const auto a = freshFolder ("gsp_rec_name_a");
    const auto b = freshFolder ("gsp_rec_name_b");
    const auto c = freshFolder (juce::String::fromUTF8 ("gsp_rec_name_ç").toRawUTF8());
    project.open (a, err);
    GainChain chain;
    project.record (-1, err);
    runEngine (engine, chain, impulseAt (6000, 500));
    project.stop();
    // reference music inside the project folder
    const auto ref = a.getChildFile ("ref.wav");
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (ref);
        juce::WavAudioFormat wav;
        auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (fs).withNumChannels (2).withBitsPerSample (24));
        juce::AudioBuffer<float> buf (2, 4800);
        buf.clear();
        w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
    }
    CHECK (project.setBacking (ref, err), "%s", err.toRawUTF8());
    project.play(); // renaming while playing must stop and close the files first

    CHECK (project.rename ("gsp_rec_name_b", err), "%s", err.toRawUTF8());
    CHECK (project.getFolder() == b && ! a.exists() && b.getChildFile ("session.json").existsAsFile(), "folder renamed");
    CHECK (project.session().tracks.size() == 1, "tracks kept");
    CHECK (juce::File (project.session().backingFile) == b.getChildFile ("ref.wav"), "reference music moved with the project: %s",
           project.session().backingFile.toRawUTF8());
    CHECK (project.getLastNotice().isEmpty() || ! project.getLastNotice().contains ("encontrado"), "no missing-file notice");
    auto [at, v] = playPeak (engine, project, 8000);
    CHECK (at == 500, "plays after rename (%d)", at);

    // a name that is taken is refused and nothing changes
    c.createDirectory();
    CHECK (! project.rename (juce::String::fromUTF8 ("gsp_rec_name_ç"), err) && err.isNotEmpty(), "existing name refused");
    CHECK (project.getFolder() == b && project.isOpen(), "still open after refusal");
    c.deleteRecursively();

    const bool trashed = project.moveToTrash (err);
    std::printf ("  move to trash: %s %s\n", trashed ? "ok" : "failed", err.toRawUTF8());
    CHECK (trashed && ! b.exists() && ! project.isOpen(), "project in the trash");
}

} // namespace

void runRecordingTests()
{
    runTest ("Recording: record, latency compensation, play back, reopen", testRecordAndPlayBack);
    runTest ("Recording: overdub, volume, pan, solo, mute, record over, export", testOverdubAndMixer);
    runTest ("Recording: re-amp through a new sound", testReamp);
    runTest ("Recording: reference music (44.1 kHz) and click", testClickAndReference);
    runTest ("Recording: read-ahead playback from the middle", testBufferedPlayback);
    runTest ("Recording: session file", testSessionJson);
    runTest ("Recording: live sound unchanged through the studio", testLiveSoundUnchanged);
    runTest ("Latency: the chain itself adds no delay", testChainAddsNoDelay);
    runTest ("Recording: take history and the tone of each take", testTakesAndTone);
    runTest ("Recording: rename and delete a project", testRenameAndTrash);
    runTest ("Editing: split, move, trim, delete, undo / redo", testClipEditing);
    runTest ("Editing: punch-in with pre-roll, re-amp of an edited track", testPunchIn);
    runTest ("Editing: projects from version 0.4 still open", testOldSessionStillOpens);
    runTest ("Reference music: change the key, keep the tempo", testTranspose);
    runTest ("Mastering: loudness meter, -14 LUFS, -1 dBTP", testMastering);
}

// ------------------------------------------------------------------ latency calibration
#include "studio/LatencyCalibrator.h"

namespace
{
// runs the calibrator against a simulated interface: output -> delay -> gain -> filter -> noise -> input
gsp::studio::LatencyCalibrator::Result simulateLoopback (int delay, float gain, float noise, bool lowpass, int block, unsigned seed = 1)
{
    gsp::studio::LatencyCalibrator cal;
    cal.prepare (48000.0);
    cal.start();
    std::vector<float> line ((size_t) delay + 1, 0.0f);
    size_t w = 0;
    std::mt19937 rng (seed);
    std::normal_distribution<float> nd (0.0f, 1.0f);
    std::vector<float> in ((size_t) block), out ((size_t) block);
    float lp = 0.0f, prevOut = 0.0f;
    int guard = 0;
    while (cal.isRunning() && guard++ < 100000)
    {
        cal.process (in.data(), out.data(), block);
        // what comes back in the next callback (a real interface is never faster than one block)
        for (int i = 0; i < block; ++i)
        {
            line[w] = out[(size_t) i];
            w = (w + 1) % line.size();
            float s = line[w] * gain; // sample sent `delay` samples ago
            if (lowpass) { lp += 0.5f * (s - lp); s = lp; }
            in[(size_t) i] = s + noise * nd (rng);
            prevOut = s;
        }
    }
    juce::ignoreUnused (prevOut);
    return cal.analyse();
}

void testLatencyCalibration()
{
    for (int delay : { 300, 1234, 4100, 16000 })
    {
        const auto r = simulateLoopback (delay, 0.3f, 0.0005f, false, 256);
        // the simulated input arrives one callback later (as in a real interface), so the
        // whole round trip is the cable delay plus one block
        std::printf ("  loopback %d + 256 samples -> measured %d (%.2f ms), spread %d\n", delay, r.samples, r.milliseconds, r.spread);
        CHECK (r.ok && r.samples == delay + 256, "delay %d measured %d (%s)", delay, r.samples, r.error.toRawUTF8());
    }
    const auto inverted = simulateLoopback (777, -0.05f, 0.0005f, false, 64);
    CHECK (inverted.ok && inverted.samples == 777 + 64, "inverted polarity, weak signal: %d", inverted.samples);
    const auto filtered = simulateLoopback (500, 0.3f, 0.0005f, true, 512);
    CHECK (filtered.ok && std::abs (filtered.samples - (500 + 512 + 1)) <= 1, "through a low-pass (interface filters): %d", filtered.samples);

    const auto silent = simulateLoopback (500, 0.0f, 0.0005f, false, 256);
    CHECK (! silent.ok && silent.error.isNotEmpty(), "no cable: error");
    std::printf ("  no cable: %s\n", silent.error.toRawUTF8());
    const auto clipped = simulateLoopback (500, 3.0f, 0.0f, false, 256);
    CHECK (! clipped.ok, "clipping refused");
    const auto noisy = simulateLoopback (500, 0.3f, 0.3f, false, 256);
    CHECK (! noisy.ok, "buried in noise: refused (%s)", noisy.error.toRawUTF8());
}
} // namespace

void runLatencyTests()
{
    runTest ("Recording: latency calibration with a loopback cable", testLatencyCalibration);
}
