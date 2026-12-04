#pragma once

// DAW parameters of the plugin and the bridge between them and the engine.
//
// The engine (SignalChain, Pedalboard, AmpSim, ...) keeps its values in atomics, and the
// pedalboard widgets of the app write to those atomics directly. The DAW sees the same
// values as parameters (automation, generic editors, control surfaces). The bridge keeps
// both sides equal:
//   - audio thread, start of every block: a parameter the host changed (automation,
//     a control surface, our own UI) is written to the engine;
//   - message thread, ~30 times a second: an engine value changed elsewhere (pedal
//     pop-ups, presets, MIDI learn targets) is sent to the host as a parameter change.
// A change that came from one side is not echoed back to it.
//
// Parameter ids are stable (automation in saved projects depends on them):
//   global controls   "inputGain", "gateOn", "ampGain", "cabType", "eqBass", "output", ...
//   pedals            "<pedal type>_on" and "<pedal type>_<parameter id>", e.g. "delay_time"
// The global ids are the same keys the app uses for its MIDI targets ("ui:<id>").

#include "engine/SignalChain.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <vector>

namespace gsp::plugin
{

class ParameterBridge
{
public:
    // Creates every parameter, adds it to `processor` (which owns it) and binds it to `chain`.
    // `followHostTempo` is the plugin's own switch for syncing BPM to the DAW.
    ParameterBridge (juce::AudioProcessor& processor, SignalChain& chain, std::atomic<bool>& followHostTempo);

    // audio thread: host -> engine. Returns true if a pedal value changed (the UI refreshes).
    bool applyHostChanges() noexcept;
    // message thread: engine -> host (values changed outside the host since the last call)
    void pushEngineChanges();
    // After a preset or a saved state replaced the engine values: every parameter takes the
    // engine's value, even one the host changed and the audio thread hasn't applied yet.
    void sendAllEngineValues();

    juce::RangedAudioParameter* find (const juce::String& id) const;
    int size() const noexcept { return (int) bindings.size(); }

    // Sets a parameter from the UI / MIDI (message thread), as a complete gesture.
    void setFromUi (const juce::String& id, float plainValue);
    void setNormalisedFromUi (const juce::String& id, float normalised);

private:
    struct Binding
    {
        juce::RangedAudioParameter* param = nullptr;
        std::function<float()> get;        // engine value, in the parameter's units
        std::function<void (float)> set;   // writes the engine (audio thread safe)
        bool isPedal = false;
        // The parameter value last written to the engine (by the audio thread, or by the
        // message thread when it sends an engine change to the host).
        std::atomic<float> lastHost { 0.0f };
    };

    Binding* binding (const juce::String& id);
    void add (std::unique_ptr<juce::RangedAudioParameter> p, std::function<float()> get,
              std::function<void (float)> set, bool isPedal = false);

    juce::AudioProcessor& processor;
    std::vector<std::unique_ptr<Binding>> bindings;
};

} // namespace gsp::plugin
