// The plugin's processor: parameters, audio with the DAW's channel layouts, automation in
// both directions, state saved in the DAW project, DAW tempo, MIDI learn from the track,
// and loading pedaleiras in the app's format.

#include "TestUtil.h"

#include "PluginProcessor.h"

#include <set>

using namespace gsptest;
using gsp::plugin::PluginProcessor;

namespace
{
float plain (juce::RangedAudioParameter* p) { return p->convertFrom0to1 (p->getValue()); }

void setPlain (juce::RangedAudioParameter* p, float v) { p->setValueNotifyingHost (p->convertTo0to1 (v)); }

// Runs `blocks` stereo blocks of a guitar-like signal; returns the left output.
std::vector<float> run (PluginProcessor& proc, int blocks, int blockSize = 256, juce::MidiBuffer* midiIn = nullptr)
{
    const auto in = guitarLikeSignal (blocks * blockSize, 48000.0);
    std::vector<float> out;
    juce::AudioBuffer<float> buffer (2, blockSize);
    for (int b = 0; b < blocks; ++b)
    {
        for (int c = 0; c < 2; ++c)
            buffer.copyFrom (c, 0, in.data() + b * blockSize, blockSize);
        juce::MidiBuffer midi;
        if (midiIn != nullptr && b == 0)
            midi = *midiIn;
        proc.processBlock (buffer, midi);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);
    }
    return out;
}

juce::File firstNamExample()
{
    return juce::File (GSP_NAM_EXAMPLES).getChildFile ("wavenet.nam");
}

struct FakePlayHead final : juce::AudioPlayHead
{
    double bpm = 90.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        return p;
    }
};

void testParameters()
{
    PluginProcessor proc;
    auto& params = proc.getBridge();
    std::set<juce::String> ids;
    for (auto* p : proc.getParameters())
        if (auto* h = dynamic_cast<juce::HostedAudioProcessorParameter*> (p))
            ids.insert (h->getParameterID());
    CHECK ((int) ids.size() == params.size() && params.size() == proc.getParameters().size(), "unique ids (%d)", params.size());
    for (const char* id : { "inputGain", "gateOn", "gateThreshold", "ampOn", "ampSource", "ampModel", "ampGain", "ampMaster",
                            "cabOn", "cabMode", "cabType", "mic", "micPosition", "eqBass", "output", "hostTempo",
                            "delay_on", "delay_time", "delay_sync", "reverb_on", "tremolo_division", "compressor_on" })
        CHECK (params.find (id) != nullptr, "parameter %s exists", id);
    std::printf ("  %d parameters\n", params.size());

    // parameters start at the engine's values
    auto& chain = proc.getChain();
    CHECK (std::abs (plain (params.find ("gateThreshold")) - chain.gateThresholdDb.load()) < 1.0e-4f, "gate threshold default");
    CHECK (plain (params.find ("delay_on")) < 0.5f, "pedals start off");
    const auto& board = chain.getPedalboard();
    auto& delay = const_cast<gsp::Pedalboard&> (board).pedal (board.indexOfType ("delay"));
    CHECK (std::abs (plain (params.find ("delay_time")) - delay.get ("time")) < 0.01f, "delay time default");
}

void testAudioLayouts()
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);
    auto out = run (proc, 40);
    CHECK (allFinite (out) && rms (out) > 1.0e-4, "stereo in/out produces sound (rms %g)", rms (out));

    // a block larger than announced, and mono in -> stereo out
    juce::AudioProcessor::BusesLayout mono;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (proc.setBusesLayout (mono), "mono -> stereo supported");
    juce::AudioProcessor::BusesLayout surround;
    surround.inputBuses.add (juce::AudioChannelSet::create5point1());
    surround.outputBuses.add (juce::AudioChannelSet::create5point1());
    CHECK (! proc.checkBusesLayoutSupported (surround), "5.1 refused");
    proc.prepareToPlay (48000.0, 256);
    const auto in = guitarLikeSignal (1024, 48000.0);
    juce::AudioBuffer<float> buffer (2, 1024);
    buffer.clear();
    buffer.copyFrom (0, 0, in.data(), 1024);
    juce::MidiBuffer midi;
    proc.processBlock (buffer, midi);
    std::vector<float> l (buffer.getReadPointer (0), buffer.getReadPointer (0) + 1024),
                       r (buffer.getReadPointer (1), buffer.getReadPointer (1) + 1024);
    CHECK (allFinite (l) && rms (l) > 1.0e-4 && rms (r) > 1.0e-4, "oversized mono block processed on both sides");
}

void testAutomationBothWays()
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);
    auto& params = proc.getBridge();
    auto& chain = proc.getChain();
    auto& board = chain.getPedalboard();
    auto& delay = board.pedal (board.indexOfType ("delay"));

    // host -> engine (applied at the next block)
    setPlain (params.find ("eqBass"), 6.0f);
    setPlain (params.find ("delay_on"), 1.0f);
    setPlain (params.find ("delay_time"), 750.0f);
    setPlain (params.find ("ampSource"), 1.0f);
    setPlain (params.find ("micPosition"), 80.0f);
    run (proc, 1);
    CHECK (std::abs (chain.bassDb.load() - 6.0f) < 0.01f, "EQ bass automated (%g)", chain.bassDb.load());
    CHECK (delay.enabled.load(), "delay switched on by the host");
    CHECK (std::abs (delay.get ("time") - 750.0f) < 0.5f, "delay time automated (%g)", delay.get ("time"));
    CHECK (chain.ampSource.load() == gsp::SignalChain::sourceAmpModel, "amp source automated");
    CHECK (std::abs (chain.getCabinet().position.load() - 0.8f) < 0.001f, "mic position scaled to 0..1");

    // engine -> host (pedal pop-up, preset...)
    delay.set ("feedback", 0.8f);
    chain.getAmp().gain = 8.5f;
    delay.enabled = false;
    proc.runMessageThreadWork();
    CHECK (std::abs (plain (params.find ("delay_feedback")) - 0.8f) < 0.001f, "pedal knob reaches the DAW");
    CHECK (std::abs (plain (params.find ("ampGain")) - 8.5f) < 0.01f, "amp knob reaches the DAW");
    CHECK (plain (params.find ("delay_on")) < 0.5f, "footswitch reaches the DAW");
    // ... and is not undone by the next block
    run (proc, 2);
    CHECK (std::abs (delay.get ("feedback") - 0.8f) < 0.001f && ! delay.enabled.load(), "engine values kept after the echo");

    // a pedal taken off the board can't be switched on by automation
    board.setOnBoard (board.indexOfType ("chorus"), false);
    setPlain (params.find ("chorus_on"), 1.0f);
    run (proc, 1);
    CHECK (! board.pedal (board.indexOfType ("chorus")).enabled.load(), "off-board pedal stays off");
}

void testStateRoundTrip()
{
    juce::MemoryBlock saved;
    juce::String boardBefore;
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 256);
        auto& chain = proc.getChain();
        auto& board = chain.getPedalboard();
        juce::String error;
        const bool loaded = proc.loadCapture (firstNamExample(), error);
        CHECK (loaded, "capture loads: %s", error.toRawUTF8());
        board.pedal (board.indexOfType ("delay")).enabled = true;
        board.pedal (board.indexOfType ("delay")).set ("time", 333.0f);
        board.pedal (board.indexOfType ("reverb")).enabled = true;
        auto order = board.getOrder();
        std::reverse (order.begin(), order.end());
        board.setOrder (order);
        chain.getAmp().voicingIndex = 2;
        chain.getCabinet().micIndex = 1;
        chain.inputGainDb = 4.5f;
        chain.outputGainDb = -3.0f;
        proc.followHostTempo = false;
        board.tempo().bpm = 97.0;
        proc.getMidiMap().startLearning ("fx:delay:on", gsp::midi::Kind::toggle, "DELAY");
        proc.handleMidi (juce::MidiMessage::controllerEvent (1, 20, 127));
        proc.runMessageThreadWork();
        proc.getStateInformation (saved);
        boardBefore = juce::JSON::toString (proc.boardState(), true);
    }
    PluginProcessor restored;
    restored.prepareToPlay (48000.0, 256);
    restored.setStateInformation (saved.getData(), (int) saved.getSize());
    const auto boardAfter = juce::JSON::toString (restored.boardState(), true);
    CHECK (boardAfter == boardBefore, "board state restored\n%s\n---\n%s", boardBefore.toRawUTF8(), boardAfter.toRawUTF8());
    auto& chain = restored.getChain();
    CHECK (std::abs (chain.inputGainDb.load() - 4.5f) < 1.0e-4f, "input gain restored");
    CHECK (! restored.followHostTempo.load(), "DAW tempo switch restored");
    CHECK (restored.getCaptureFile() == firstNamExample() && chain.getCaptureName().isNotEmpty(), "capture reloaded");
    CHECK (restored.getMidiMap().bindingFor ("fx:delay:on") != nullptr, "MIDI mapping restored");
    auto& params = restored.getBridge();
    CHECK (plain (params.find ("delay_on")) > 0.5f && std::abs (plain (params.find ("delay_time")) - 333.0f) < 0.5f,
           "parameters show the restored values");
    CHECK (std::abs (plain (params.find ("ampModel")) - 2.0f) < 0.01f && std::abs (plain (params.find ("output")) + 3.0f) < 0.01f,
           "amp model and output restored");

    // a value the host set without an audio block in between is saved, and a restore wins
    // over a value the host set afterwards (DAW stopped: no blocks run)
    auto* gate = params.find ("gateThreshold");
    setPlain (gate, -40.0f);
    juce::MemoryBlock stopped;
    restored.getStateInformation (stopped);
    setPlain (gate, -80.0f);
    restored.setStateInformation (stopped.getData(), (int) stopped.getSize());
    CHECK (std::abs (plain (gate) + 40.0f) < 0.01f && std::abs (chain.gateThresholdDb.load() + 40.0f) < 0.01f,
           "restore with the transport stopped (%g, %g)", plain (gate), chain.gateThresholdDb.load());
    run (restored, 1);
    CHECK (std::abs (chain.gateThresholdDb.load() + 40.0f) < 0.01f, "the next block keeps the restored value");

    // garbage is ignored
    const char junk[] = "not json";
    const auto boardNow = juce::JSON::toString (restored.boardState(), true);
    restored.setStateInformation (junk, (int) sizeof (junk));
    CHECK (juce::JSON::toString (restored.boardState(), true) == boardNow, "invalid state ignored");
}

void testHostTempo()
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);
    FakePlayHead playHead;
    proc.setPlayHead (&playHead);
    run (proc, 1);
    CHECK (std::abs (proc.getBpm() - 90.0) < 1.0e-9 && proc.isHostTempoActive(), "follows the DAW (%g)", proc.getBpm());
    playHead.bpm = 140.0;
    run (proc, 1);
    CHECK (std::abs (proc.getBpm() - 140.0) < 1.0e-9, "tempo change followed");

    setPlain (proc.getBridge().find ("hostTempo"), 0.0f);
    run (proc, 1);
    proc.setBpm (100.0);
    run (proc, 1);
    CHECK (std::abs (proc.getBpm() - 100.0) < 1.0e-9 && ! proc.isHostTempoActive(), "own BPM when switched off");
    proc.setPlayHead (nullptr);
}

void testMidiFromTrack()
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);
    auto& params = proc.getBridge();
    auto& board = proc.getChain().getPedalboard();

    // learn: the next CC on the track is bound
    proc.startMidiLearn ("fx:delay:on", gsp::midi::Kind::toggle, "DELAY");
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 20, 127), 0);
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 20, 0), 10); // momentary switch released
    run (proc, 1, 256, &midi);
    proc.runMessageThreadWork();
    CHECK (proc.getMidiMap().bindingFor ("fx:delay:on") != nullptr, "learned from the track");
    CHECK (! board.pedal (board.indexOfType ("delay")).enabled.load(), "the learning press does not switch");

    // press: switches the delay on, in the engine and for the DAW
    juce::MidiBuffer press;
    press.addEvent (juce::MidiMessage::controllerEvent (1, 20, 127), 0);
    press.addEvent (juce::MidiMessage::controllerEvent (1, 20, 0), 5);
    run (proc, 1, 256, &press);
    proc.runMessageThreadWork();
    CHECK (board.pedal (board.indexOfType ("delay")).enabled.load(), "footswitch press switches the delay on");
    CHECK (plain (params.find ("delay_on")) > 0.5f, "the DAW sees it");

    // a knob of the rack ("ui:" targets are the parameter ids)
    proc.startMidiLearn ("ui:output", gsp::midi::Kind::continuous, "VOLUME");
    proc.handleMidi (juce::MidiMessage::controllerEvent (1, 7, 10));
    proc.handleMidi (juce::MidiMessage::controllerEvent (1, 7, 127));
    CHECK (std::abs (proc.getChain().outputGainDb.load() - 12.0f) < 0.01f, "CC 127 = maximum output (%g)", proc.getChain().outputGainDb.load());
    CHECK (std::abs (plain (params.find ("output")) - 12.0f) < 0.01f, "output parameter follows");

    // the tuner command
    proc.startMidiLearn ("cmd:tuner", gsp::midi::Kind::press, "AFINADOR");
    proc.handleMidi (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));
    proc.handleMidi (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));
    CHECK (proc.isTunerOn(), "tuner switched by MIDI");
    proc.setTunerOn (false);

    // the clock and sysex don't fill the queue
    juce::MidiBuffer noise;
    for (int i = 0; i < 2000; ++i)
        noise.addEvent (juce::MidiMessage::midiClock(), i % 256);
    run (proc, 1, 256, &noise);
    proc.runMessageThreadWork();
    CHECK (board.pedal (board.indexOfType ("delay")).enabled.load(), "MIDI clock changes nothing");
}

// A pedaleira written by the app (MainComponent::boardStateVar) loads in the plugin.
void testAppPreset()
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);
    const auto preset = juce::JSON::parse (R"({
        "pedalboard": { "bpm": 110.0, "order": ["boost", "amp", "reverb", "delay"],
                        "pedals": { "delay": { "enabled": true, "onBoard": true, "params": { "time": 500.0, "mix": 0.4 } },
                                    "reverb": { "enabled": true, "params": {} } } },
        "amp": { "source": "amp", "model": "", "gain": 7.0, "volume": 4.0, "bass": 6.0, "middle": 5.5, "treble": 6.5,
                 "presence": 3.0, "master": 8.0, "cabinetMode": "simulated", "cabinet": "", "mic": "",
                 "micPosition": 40.0, "micDistance": 20.0 },
        "capture": "", "ir": "", "captureOn": true, "irOn": false, "normalise": false, "gateOn": false,
        "gateThreshold": -50.0, "bass": 2.0, "middle": -1.0, "treble": 3.0, "outputGain": -6.0 })");
    proc.applyBoardState (preset);
    auto& chain = proc.getChain();
    auto& board = chain.getPedalboard();
    CHECK (chain.ampSource.load() == gsp::SignalChain::sourceAmpModel && std::abs (chain.getAmp().gain.load() - 7.0f) < 1.0e-4f, "amp");
    CHECK (std::abs (chain.getCabinet().position.load() - 0.4f) < 1.0e-4f, "mic position from percent");
    CHECK (! chain.irEnabled.load() && ! chain.gateEnabled.load() && ! chain.normaliseLoudness.load(), "switches");
    CHECK (std::abs (chain.gateThresholdDb.load() + 50.0f) < 1.0e-4f && std::abs (chain.outputGainDb.load() + 6.0f) < 1.0e-4f, "levels");
    CHECK (board.pedal (board.indexOfType ("delay")).enabled.load() && std::abs (board.pedal (board.indexOfType ("delay")).get ("time") - 500.0f) < 0.01f, "pedals");
    CHECK (std::abs (board.tempo().bpm.load() - 110.0) < 1.0e-9, "bpm");
    {
        const auto order = board.getOrder();
        const auto pos = [&] (int slot) { return std::find (order.begin(), order.end(), slot) - order.begin(); };
        CHECK (pos (board.indexOfType ("boost")) < pos (gsp::Pedalboard::ampSlot)
                   && pos (gsp::Pedalboard::ampSlot) < pos (board.indexOfType ("reverb"))
                   && pos (board.indexOfType ("reverb")) < pos (board.indexOfType ("delay")), "order");
    }
    auto& params = proc.getBridge();
    CHECK (std::abs (plain (params.find ("ampGain")) - 7.0f) < 0.01f && plain (params.find ("gateOn")) < 0.5f, "the DAW sees the preset at once");

    // and what the plugin saves has the app's keys
    const auto saved = proc.boardState();
    for (const char* key : { "pedalboard", "amp", "capture", "ir", "captureOn", "irOn", "normalise", "gateOn", "gateThreshold",
                             "bass", "middle", "treble", "outputGain" })
        CHECK (saved.hasProperty (key), "saved preset has %s", key);
    for (const char* key : { "source", "model", "gain", "volume", "bass", "middle", "treble", "presence", "master",
                             "cabinetMode", "cabinet", "mic", "micPosition", "micDistance" })
        CHECK (saved["amp"].hasProperty (key), "saved amp has %s", key);
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    runTest ("Plugin parameters", testParameters);
    runTest ("Plugin audio: channel layouts and block sizes", testAudioLayouts);
    runTest ("Plugin automation, host <-> engine", testAutomationBothWays);
    runTest ("Plugin state saved in the DAW project", testStateRoundTrip);
    runTest ("Plugin follows the DAW tempo", testHostTempo);
    runTest ("Plugin MIDI from the track", testMidiFromTrack);
    runTest ("Plugin loads the app's pedaleiras", testAppPreset);
    std::printf ("\n%d checks, %d failures, %d skipped\n", checks, failures, skipped);
    return failures == 0 ? 0 : 1;
}
