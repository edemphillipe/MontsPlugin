#pragma once

// Guitar Studio Pro as a VST3 / AU plugin: the app's pedalboard (input, noise gate, pedals,
// AMP, cabinet, EQ, output) in a DAW track, without the recording tab.
//
//  - Every control is a DAW parameter (automation), see PluginParameters.h.
//  - The whole state (parameters, pedal order, capture and IR files, MIDI mappings) is
//    saved in the DAW project.
//  - Delays and modulations in TAP/sync mode follow the DAW's tempo (can be switched off).
//  - Pedaleiras (whole-board presets) are the same files as the app's, in the same folder.
//  - MIDI arriving on the plugin's track drives the same MIDI-learn mappings as the app
//    (footswitches, knobs, Program Change switching pedaleiras).

#include "PluginParameters.h"

#include "engine/SignalChain.h"
#include "midi/MidiMap.h"
#include "presets/PresetStore.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>

namespace gsp::plugin
{

struct SharedSettings;

class PluginProcessor final : public juce::AudioProcessor, private juce::Timer
{
public:
    PluginProcessor();
    ~PluginProcessor() override;

    // ---- juce::AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Guitar Studio Pro"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; } // delay and reverb tails

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- used by the editor (message thread)
    SignalChain& getChain() noexcept { return chain; }
    ParameterBridge& getBridge() noexcept { return *parameters; }

    bool loadCapture (const juce::File&, juce::String& error);
    bool loadImpulseResponse (const juce::File&, juce::String& error);
    void clearImpulseResponse();
    juce::File getCaptureFile() const { return captureFile; }
    juce::File getImpulseResponseFile() const { return irFile; }

    // pedaleiras (same files as the app)
    juce::StringArray presetNames() const { return presets.names(); }
    juce::String getCurrentPreset() const { return currentPreset; }
    bool loadPreset (const juce::String& name);
    bool savePreset (const juce::String& name, juce::String& error);
    bool deletePreset (const juce::String& name);
    void stepPreset (int delta);   // next / previous in the list
    bool loadPresetAt (int index); // Program Change

    // Board state in the app's preset format (also what the DAW project stores)
    juce::var boardState() const;
    void applyBoardState (const juce::var&);

    // tempo
    std::atomic<bool> followHostTempo { true };
    bool isHostTempoActive() const noexcept { return followHostTempo.load() && hostTempoKnown.load(); }
    double getBpm() const noexcept { return const_cast<SignalChain&> (chain).getPedalboard().tempo().bpm.load(); }
    void setBpm (double bpm);
    void tap();

    // tuner (the output is muted while it is on)
    bool isTunerOn() const noexcept { return chain.muteOutput.load(); }
    void setTunerOn (bool on) { chain.muteOutput = on; ++uiChanges; }

    // MIDI (message thread)
    midi::MidiMap& getMidiMap() noexcept { return midiMap; }
    void startMidiLearn (const juce::String& target, midi::Kind, const juce::String& label);
    void midiMapChanged();           // a mapping or setting changed in the UI
    double lastMidiTime() const noexcept { return midiLastMessage; }
    // A short text for the editor's banner ("Pedaleira: X", "MIDI: ... = CC 20"), with a serial
    // number that changes with every new text.
    juce::String getBanner (int& serial) const { serial = bannerSerial; return bannerText; }
    // Feeds a MIDI message as if it had arrived on the track (also used by the tests).
    void handleMidi (const juce::MidiMessage&);

    // capture library (shared by all instances, kept in the plugin's settings file)
    juce::File getLibraryFolder() const;
    void setLibraryFolder (const juce::File&);
    juce::StringArray getFavourites() const;
    void setFavourites (const juce::StringArray&);
    float getEditorScale() const;
    void setEditorScale (float);

    // The editor polls this: it changes whenever something it shows was changed from outside
    // the editor (state loaded, preset, MIDI, automation of a pedal).
    int getUiChanges() const noexcept { return uiChanges.load(); }
    // Pedal order / pedals on the board changed: the pedalboard view must be rebuilt.
    int getStructureChanges() const noexcept { return structureChanges.load(); }

    static juce::File presetFolder();

    // What the timer does ~30 times a second on the message thread: MIDI from the track,
    // engine changes to the DAW, freeing old captures. Public for the tests.
    void runMessageThreadWork();

private:
    void timerCallback() override;
    void applyMidiAction (const midi::Action&);
    void showBanner (const juce::String&);
    void saveSettings();
    juce::PropertiesFile& settings() const;

    juce::SharedResourcePointer<SharedSettings> sharedSettings;
    SignalChain chain;
    std::unique_ptr<ParameterBridge> parameters;

    juce::HeapBlock<float> monoIn, outL, outR;
    int bufferSize = 0;
    std::atomic<bool> hostTempoKnown { false };
    std::atomic<bool> pedalsTouchedByHost { false };

    // MIDI from the audio thread to the message thread
    struct RawMidi { juce::uint8 bytes[3] {}; int size = 0; };
    static constexpr int midiFifoSize = 512;
    juce::AbstractFifo midiFifo { midiFifoSize };
    std::array<RawMidi, midiFifoSize> midiQueue;

    midi::MidiMap midiMap;
    double midiLastMessage = -10.0;
    juce::String bannerText;
    int bannerSerial = 0;

    PresetStore presets { presetFolder() };
    juce::String currentPreset;
    juce::File captureFile, irFile;
    TapTempo tapTempo;

    std::atomic<int> uiChanges { 0 }, structureChanges { 0 };
    mutable juce::CriticalSection stateLock; // the files and the MIDI map, for get/setStateInformation

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginProcessor)
};

} // namespace gsp::plugin
