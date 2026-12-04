#pragma once

// The plugin's window: the app's pedalboard screen (header with pedaleiras, tuner, TAP and
// MIDI; the rack with input, noise gate, AMP, cabinet, EQ and output; the pedalboard; the
// capture library) without the recording tab and the audio device settings.
// It is drawn at a fixed design size and scaled to the window, which can be resized.

#include "PluginProcessor.h"

#include "CaptureBrowser.h"
#include "LookAndFeel.h"
#include "MidiControl.h"
#include "PedalboardView.h"
#include "TunerDisplay.h"
#include "Widgets.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>

namespace gsp::plugin
{

class PluginEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit PluginEditor (PluginProcessor&);
    ~PluginEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    static constexpr int designWidth = 1400, designHeight = 880;

private:
    class Content;
    void timerCallback() override;

    PluginProcessor& processor;
    std::unique_ptr<Content> content;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginEditor)
};

} // namespace gsp::plugin
