// MIDI control: learn, continuous controls, momentary and latching switches, commands,
// channel filter, Program Change, saving, and the value conversion for parameters.

#include "TestUtil.h"

#include "midi/MidiMap.h"

using namespace gsptest;
using gsp::midi::Action;
using gsp::midi::Kind;
using gsp::midi::MidiMap;

namespace
{
juce::MidiMessage cc (int ch, int num, int val) { return juce::MidiMessage::controllerEvent (ch, num, val); }

void testLearnAndContinuous()
{
    MidiMap map;
    map.startLearning ("fx:delay:time", Kind::continuous, "ECHOES TIME");
    bool learned = false;
    auto a = map.handle (cc (1, 7, 30), 0.0, &learned);
    CHECK (learned && a.empty() && ! map.isLearning(), "learned from the first CC, without moving the control");
    CHECK (map.getBindings().size() == 1 && map.getBindings()[0].number == 7 && map.getBindings()[0].channel == 1, "binding CC 7 ch 1");

    a = map.handle (cc (1, 7, 127), 0.1);
    CHECK (a.size() == 1 && a[0].type == Action::Type::set && a[0].target == "fx:delay:time" && a[0].value == 1.0f, "CC 127 -> 1.0");
    a = map.handle (cc (1, 7, 0), 0.2);
    CHECK (a.size() == 1 && a[0].value == 0.0f, "CC 0 -> 0.0");
    a = map.handle (cc (1, 7, 64), 0.3);
    CHECK (a.size() == 1 && std::abs (a[0].value - 64.0f / 127.0f) < 1.0e-6f, "CC 64 -> half");
    CHECK (map.handle (cc (1, 8, 64), 0.4).empty() && map.handle (cc (2, 7, 64), 0.5).empty(), "other CC / channel ignored");
    CHECK (map.handle (juce::MidiMessage::noteOn (1, 7, (juce::uint8) 100), 0.6).empty(), "a note does not move a knob");

    // learning the same CC for another control moves it there; learning the control again replaces its CC
    map.startLearning ("ui:output", Kind::continuous, "VOLUME");
    map.handle (cc (1, 7, 10), 1.0);
    CHECK (map.getBindings().size() == 1 && map.getBindings()[0].target == "ui:output", "one CC drives one control");
    map.startLearning ("ui:output", Kind::continuous, "VOLUME");
    map.handle (cc (1, 11, 10), 2.0);
    CHECK (map.getBindings().size() == 1 && map.getBindings()[0].number == 11, "re-learn replaces");
    map.remove ("ui:output");
    CHECK (map.getBindings().empty() && map.handle (cc (1, 11, 100), 3.0).empty(), "removed");
}

// count toggles and the last set value for a sequence of CC values with times
std::pair<int, float> runSwitch (MidiMap& map, const std::vector<std::pair<int, double>>& seq)
{
    int toggles = 0;
    float last = -1.0f;
    for (auto [v, t] : seq)
        for (const auto& a : map.handle (cc (1, 20, v), t))
        {
            if (a.type == Action::Type::toggle) ++toggles;
            if (a.type == Action::Type::set) last = a.value;
        }
    return { toggles, last };
}

void testSwitches()
{
    // momentary footswitch: 127 on press, 0 on release
    MidiMap mom;
    mom.startLearning ("fx:od:on", Kind::toggle, "OD");
    runSwitch (mom, { { 127, 0.0 }, { 0, 0.15 } });
    CHECK (mom.getBindings()[0].momentary, "momentary detected while learning");
    auto [t1, l1] = runSwitch (mom, { { 127, 2.0 }, { 0, 2.1 }, { 127, 3.0 }, { 0, 3.2 }, { 127, 4.0 }, { 0, 6.0 } });
    CHECK (t1 == 3 && l1 < 0.0f, "3 presses = 3 flips (%d), releases ignored, even a long hold", t1);

    // latching footswitch: one message per press, 127 and 0 alternately
    MidiMap lat;
    lat.startLearning ("fx:od:on", Kind::toggle, "OD");
    runSwitch (lat, { { 127, 0.0 } });
    CHECK (! lat.getBindings()[0].momentary, "latching (no release after the learn press)");
    auto [t2, l2] = runSwitch (lat, { { 0, 5.0 } });
    CHECK (t2 == 0 && l2 == 0.0f, "latching 0 = off");
    auto [t3, l3] = runSwitch (lat, { { 127, 6.0 } });
    CHECK (t3 == 0 && l3 == 1.0f, "latching 127 = on");

    // commands: TAP with a momentary switch fires once per press
    MidiMap cmd;
    cmd.startLearning ("cmd:tap", Kind::press, "TAP");
    cmd.handle (cc (1, 20, 127), 0.0);
    cmd.handle (cc (1, 20, 0), 0.1);
    int presses = 0;
    for (double t = 1.0; t < 3.0; t += 0.5)
    {
        for (const auto& a : cmd.handle (cc (1, 20, 127), t)) presses += a.type == Action::Type::press;
        for (const auto& a : cmd.handle (cc (1, 20, 0), t + 0.08)) presses += a.type == Action::Type::press;
    }
    CHECK (presses == 4, "momentary TAP: 4 presses -> %d", presses);

    // the same with a latching switch: every message is a press
    MidiMap cmdL;
    cmdL.startLearning ("cmd:tap", Kind::press, "TAP");
    cmdL.handle (cc (1, 20, 127), 0.0);
    presses = 0;
    int v = 0;
    for (double t = 2.0; t < 4.0; t += 0.5, v = 127 - v)
        for (const auto& a : cmdL.handle (cc (1, 20, v), t)) presses += a.type == Action::Type::press;
    CHECK (presses == 4, "latching TAP: 4 presses -> %d", presses);

    // a note works as a switch too
    MidiMap note;
    note.startLearning ("cmd:record", Kind::press, "Gravar");
    note.handle (juce::MidiMessage::noteOn (3, 60, (juce::uint8) 90), 0.0);
    auto a = note.handle (juce::MidiMessage::noteOn (3, 60, (juce::uint8) 90), 1.0);
    auto off = note.handle (juce::MidiMessage::noteOff (3, 60), 1.1);
    CHECK (a.size() == 1 && a[0].type == Action::Type::press && off.empty(), "note-on presses, note-off does nothing");
}

void testProgramChangeAndChannel()
{
    MidiMap map;
    auto a = map.handle (juce::MidiMessage::programChange (5, 3), 0.0);
    CHECK (a.size() == 1 && a[0].type == Action::Type::program && a[0].value == 3.0f, "PC 3 -> program 3");
    map.channelFilter = 2;
    CHECK (map.handle (juce::MidiMessage::programChange (5, 3), 0.0).empty(), "other channel filtered");
    CHECK (map.handle (juce::MidiMessage::programChange (2, 4), 0.0).size() == 1, "filtered channel passes");
    map.programChangeOn = false;
    CHECK (map.handle (juce::MidiMessage::programChange (2, 4), 0.0).empty(), "Program Change switched off");
    // learning listens on any channel even with a filter
    map.startLearning ("fx:od:gain", Kind::continuous, "OD GAIN");
    map.handle (cc (9, 1, 0), 0.0);
    CHECK (map.getBindings().size() == 1, "learned on channel 9");
    CHECK (map.handle (cc (9, 1, 100), 1.0).empty(), "but the filter (channel 2) still applies");
    map.channelFilter = 0;
    CHECK (map.handle (cc (9, 1, 100), 1.0).size() == 1, "all channels");
    CHECK (map.handle (juce::MidiMessage::midiClock(), 1.0).empty(), "clock ignored");
}

void testSaveAndValues()
{
    MidiMap map;
    map.channelFilter = 4;
    map.programChangeOn = false;
    map.startLearning ("fx:delay:on", Kind::toggle, juce::String::fromUTF8 ("ECHOES · liga").toStdString());
    map.handle (cc (4, 80, 127), 0.0);
    map.handle (cc (4, 80, 0), 0.1);
    map.startLearning ("ui:output", Kind::continuous, "VOLUME");
    map.handle (juce::MidiMessage::noteOn (4, 40, (juce::uint8) 1), 1.0);
    const auto json = juce::JSON::toString (map.toVar());
    MidiMap back;
    back.fromVar (juce::JSON::parse (json));
    CHECK (back.channelFilter == 4 && ! back.programChangeOn && back.getBindings().size() == 2, "settings and bindings saved");
    const auto* b = back.bindingFor ("fx:delay:on");
    CHECK (b != nullptr && b->momentary && b->number == 80 && b->kind == Kind::toggle
           && juce::String::fromUTF8 (b->label.c_str()) == juce::String::fromUTF8 ("ECHOES · liga"), "binding details saved");
    const auto* n = back.bindingFor ("ui:output");
    CHECK (n != nullptr && n->source == gsp::midi::Binding::Source::note && n->number == 40, "note binding saved");

    using gsp::midi::valueFromNormalised;
    CHECK (valueFromNormalised (-40.0f, 12.0f, 0.5f, false, 0) == -14.0f, "linear");
    CHECK (std::abs (valueFromNormalised (100.0f, 10000.0f, 0.5f, true, 0) - 1000.0f) < 0.01f, "log midpoint = 1 kHz");
    CHECK (valueFromNormalised (0.0f, 5.0f, 0.0f, false, 6) == 0.0f && valueFromNormalised (0.0f, 5.0f, 1.0f, false, 6) == 5.0f
           && valueFromNormalised (0.0f, 5.0f, 0.5f, false, 6) == 3.0f, "selector steps through all choices");
    std::printf ("  selector with 6 choices: CC 0..127 -> ");
    int last = -1;
    for (int v = 0; v <= 127; ++v)
    {
        const int c = (int) valueFromNormalised (0.0f, 5.0f, (float) v / 127.0f, false, 6);
        if (c != last) std::printf ("%d@%d ", c, v);
        last = c;
    }
    std::printf ("\n");
}
} // namespace

void runMidiTests()
{
    runTest ("MIDI: learn and knobs", testLearnAndContinuous);
    runTest ("MIDI: momentary and latching footswitches, commands, notes", testSwitches);
    runTest ("MIDI: Program Change and channel", testProgramChangeAndChannel);
    runTest ("MIDI: saving and parameter values", testSaveAndValues);
}
