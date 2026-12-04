#pragma once

// MIDI control in the UI:
//  - any knob / footswitch tagged with tag() can be learned with a right-click
//    ("Aprender MIDI"), wherever it is (main window or a pedal pop-up);
//  - MidiPanel is the "MIDI" window: inputs, channel, Program Change, commands and the
//    list of mappings.

#include "LookAndFeel.h"

#include "midi/MidiMap.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <functional>

namespace gsp::ui
{

// marks a control as MIDI-learnable
void tagMidi (juce::Component& c, const juce::String& target, midi::Kind kind, const juce::String& label);

// Right-click on a tagged control (or any child of one) shows the MIDI menu.
class MidiLearnMouse final : public juce::MouseListener
{
public:
    MidiLearnMouse();
    ~MidiLearnMouse() override;
    static MidiLearnMouse* get(); // the app's instance (pedal pop-ups attach to it)

    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;

    std::function<void (const juce::String& target, midi::Kind, const juce::String& label)> onLearn;
    std::function<void (const juce::String& target)> onForget;
    std::function<juce::String (const juce::String& target)> describe; // "CC 20 (canal 1)" or empty
};

// true for right-clicks (controls ignore them, the MIDI menu uses them)
inline bool isMidiMenuClick (const juce::MouseEvent& e) { return e.mods.isPopupMenu(); }

struct MidiCommand
{
    const char* target;
    const char* name;
    midi::Kind kind;
};
const std::vector<MidiCommand>& midiCommands();

class MidiPanel final : public juce::Component
{
public:
    // insideDaw: the plugin version (MIDI comes from the DAW track, no recording commands)
    MidiPanel (midi::MidiMap& map, juce::StringArray presetNames, bool insideDaw = false);
    void paint (juce::Graphics&) override;
    void resized() override;
    void rebuild(); // after a learn / change

    // input devices: name -> enabled
    std::function<std::vector<std::pair<juce::String, bool>>()> listInputs;
    std::function<void (const juce::String& name, bool enabled)> setInputEnabled;
    std::function<void (const juce::String& target, midi::Kind, const juce::String& label)> onLearn;
    std::function<void()> onChanged; // settings or mappings changed (save)

private:
    midi::MidiMap& map;
    juce::StringArray presets;
    bool insideDaw = false;
    juce::Label title, inputsTitle, mapTitle, cmdTitle, hint, pcInfo;
    juce::OwnedArray<juce::ToggleButton> inputToggles;
    juce::ComboBox channel;
    juce::ToggleButton programChange { "Program Change troca de pedaleira" };
    juce::OwnedArray<juce::Label> cmdLabels;
    juce::OwnedArray<juce::TextButton> cmdButtons;
    juce::Component list;
    juce::Viewport viewport;
    juce::OwnedArray<juce::Component> rows;
    juce::OwnedArray<juce::Component> ownedRowParts; // labels and buttons inside the rows
};

} // namespace gsp::ui
