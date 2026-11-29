#pragma once

// MIDI control: which button / knob / pedal of a MIDI controller moves which control of
// the app ("MIDI Learn"), plus Program Change to switch whole pedalboards.
//
// Targets are plain strings chosen by the app, for example
//   "fx:delay:time"   a pedal parameter        (continuous)
//   "fx:delay:on"     a pedal footswitch       (toggle)
//   "cmd:tap"         a command                (press)
//
// How a message moves a control depends on the kind of control:
//   continuous: a CC sets the value (0..127 -> 0..1). Notes are ignored.
//   toggle:     a momentary switch (sends 127 when pressed, 0 when released) flips the
//               state on each press; a latching switch (one message per press, 127 / 0
//               alternately) sets on with 127 and off with 0. Notes flip on note-on.
//   press:      fires once per press of a momentary switch, or once per message of a
//               latching switch. Notes fire on note-on.
// Whether a CC switch is momentary is found while learning: momentary switches send the
// release right after the press.
//
// Not thread-safe: use it on one thread (the app uses the message thread).

#include <juce_audio_basics/juce_audio_basics.h>

#include <optional>
#include <string>
#include <vector>

namespace gsp::midi
{

enum class Kind { continuous, toggle, press };

struct Binding
{
    enum class Source { cc, note };
    Source source = Source::cc;
    int channel = 0;          // 1..16 (the channel it was learned on)
    int number = 0;           // CC or note number
    std::string target;
    Kind kind = Kind::continuous;
    bool momentary = false;   // CC switches only
    std::string label;        // shown in the list, e.g. "ECHOES · TIME"

    juce::String sourceText() const; // "CC 20 (canal 1)"
};

struct Action
{
    enum class Type { set, toggle, press, program };
    Type type = Type::set;
    std::string target;   // empty for program
    float value = 0.0f;   // set: 0..1 (toggle targets: 0 or 1); program: the program number (0..127)
};

class MidiMap
{
public:
    // Learning: the next CC or note (on any channel) is bound to `target`. Any earlier
    // binding of that target, or of that CC / note, is replaced.
    void startLearning (const std::string& target, Kind kind, const std::string& label);
    void cancelLearning() { learning.reset(); }
    bool isLearning() const { return learning.has_value(); }
    std::string learningLabel() const { return learning ? learning->label : std::string(); }

    // Feeds one message (time in seconds, any steady clock) and returns what to do.
    // `learned` (optional) is set to true when this message completed a learn.
    std::vector<Action> handle (const juce::MidiMessage& m, double timeSeconds, bool* learned = nullptr);

    const std::vector<Binding>& getBindings() const { return bindings; }
    const Binding* bindingFor (const std::string& target) const;
    void remove (const std::string& target);
    void clear() { bindings.clear(); }

    // settings
    int channelFilter = 0;          // 0 = all channels, otherwise 1..16
    bool programChangeOn = true;    // Program Change switches pedalboards

    juce::var toVar() const;
    void fromVar (const juce::var&);

private:
    struct Learning { std::string target; Kind kind; std::string label; };
    std::optional<Learning> learning;
    std::vector<Binding> bindings;

    // state for momentary detection and press handling
    struct Recent { int index = -1; double pressTime = -1.0; bool fromLearn = false; };
    Recent recent;
};

// Converts 0..1 from a controller to a parameter value, following the parameter's
// range: logarithmic ranges are swept logarithmically and selectors step through
// their choices.
float valueFromNormalised (float minValue, float maxValue, float normalised, bool logarithmic, int numChoices);

} // namespace gsp::midi
