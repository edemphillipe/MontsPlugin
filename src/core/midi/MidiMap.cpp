#include "midi/MidiMap.h"

#include <cmath>

namespace gsp::midi
{

juce::String Binding::sourceText() const
{
    return (source == Source::cc ? "CC " : "Nota ") + juce::String (number) + " (canal " + juce::String (channel) + ")";
}

void MidiMap::startLearning (const std::string& target, Kind kind, const std::string& label)
{
    learning = Learning { target, kind, label };
}

const Binding* MidiMap::bindingFor (const std::string& target) const
{
    for (const auto& b : bindings)
        if (b.target == target)
            return &b;
    return nullptr;
}

void MidiMap::remove (const std::string& target)
{
    for (auto it = bindings.begin(); it != bindings.end(); ++it)
        if (it->target == target)
        {
            bindings.erase (it);
            recent = {};
            return;
        }
}

std::vector<Action> MidiMap::handle (const juce::MidiMessage& m, double t, bool* learned)
{
    if (learned != nullptr)
        *learned = false;
    std::vector<Action> out;
    const int ch = m.getChannel();
    if (ch == 0)
        return out; // system messages

    const bool isCc = m.isController();
    const bool isNoteOn = m.isNoteOn();
    const bool isNoteOff = m.isNoteOff();

    if (learning && (isCc || isNoteOn))
    {
        Binding b;
        b.source = isCc ? Binding::Source::cc : Binding::Source::note;
        b.channel = ch;
        b.number = isCc ? m.getControllerNumber() : m.getNoteNumber();
        b.target = learning->target;
        b.kind = learning->kind;
        b.label = learning->label;
        for (auto it = bindings.begin(); it != bindings.end();)
        {
            const bool sameSource = it->source == b.source && it->channel == b.channel && it->number == b.number;
            it = (sameSource || it->target == b.target) ? bindings.erase (it) : it + 1;
        }
        bindings.push_back (b);
        learning.reset();
        recent = { (int) bindings.size() - 1, t, true };
        if (learned != nullptr)
            *learned = true;
        return out; // the learning press itself does not move the control
    }

    if (m.isProgramChange())
    {
        if (programChangeOn && (channelFilter == 0 || channelFilter == ch))
            out.push_back ({ Action::Type::program, {}, (float) m.getProgramChangeNumber() });
        return out;
    }

    if (! (isCc || isNoteOn || isNoteOff))
        return out;
    if (channelFilter != 0 && channelFilter != ch)
        return out;

    const auto src = isCc ? Binding::Source::cc : Binding::Source::note;
    const int number = isCc ? m.getControllerNumber() : m.getNoteNumber();
    for (int i = 0; i < (int) bindings.size(); ++i)
    {
        auto& b = bindings[(size_t) i];
        if (b.source != src || b.number != number || b.channel != ch)
            continue;

        if (src == Binding::Source::note)
        {
            if (! isNoteOn)
                continue;
            if (b.kind == Kind::continuous)
                continue;
            out.push_back ({ b.kind == Kind::toggle ? Action::Type::toggle : Action::Type::press, b.target, 1.0f });
            continue;
        }

        const int v = m.getControllerValue();
        if (b.kind == Kind::continuous)
        {
            out.push_back ({ Action::Type::set, b.target, (float) v / 127.0f });
            continue;
        }

        const bool high = v >= 64;
        // the release that follows the press used for learning: a momentary switch
        if (recent.fromLearn && recent.index == i)
        {
            recent.fromLearn = false;
            if (! high && t - recent.pressTime < 0.8)
            {
                b.momentary = true;
                continue;
            }
        }

        if (b.momentary)
        {
            if (! high)
                continue; // release
            recent = { i, t, false };
            out.push_back ({ b.kind == Kind::toggle ? Action::Type::toggle : Action::Type::press, b.target, 1.0f });
        }
        else if (b.kind == Kind::toggle)
            out.push_back ({ Action::Type::set, b.target, high ? 1.0f : 0.0f });
        else
            out.push_back ({ Action::Type::press, b.target, 1.0f });
    }
    return out;
}

juce::var MidiMap::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("channel", channelFilter);
    o->setProperty ("programChange", programChangeOn);
    juce::Array<juce::var> list;
    for (const auto& b : bindings)
    {
        auto* e = new juce::DynamicObject();
        e->setProperty ("source", b.source == Binding::Source::cc ? "cc" : "note");
        e->setProperty ("channel", b.channel);
        e->setProperty ("number", b.number);
        e->setProperty ("target", juce::String (b.target));
        e->setProperty ("kind", b.kind == Kind::continuous ? "continuous" : b.kind == Kind::toggle ? "toggle" : "press");
        e->setProperty ("momentary", b.momentary);
        e->setProperty ("label", juce::String::fromUTF8 (b.label.c_str()));
        list.add (juce::var (e));
    }
    o->setProperty ("bindings", list);
    return juce::var (o);
}

void MidiMap::fromVar (const juce::var& v)
{
    bindings.clear();
    recent = {};
    channelFilter = juce::jlimit (0, 16, (int) v.getProperty ("channel", 0));
    programChangeOn = (bool) v.getProperty ("programChange", true);
    if (auto* list = v.getProperty ("bindings", {}).getArray())
        for (const auto& e : *list)
        {
            Binding b;
            b.source = e.getProperty ("source", "cc").toString() == "note" ? Binding::Source::note : Binding::Source::cc;
            b.channel = juce::jlimit (1, 16, (int) e.getProperty ("channel", 1));
            b.number = juce::jlimit (0, 127, (int) e.getProperty ("number", 0));
            b.target = e.getProperty ("target", {}).toString().toStdString();
            const auto kind = e.getProperty ("kind", "continuous").toString();
            b.kind = kind == "toggle" ? Kind::toggle : kind == "press" ? Kind::press : Kind::continuous;
            b.momentary = (bool) e.getProperty ("momentary", false);
            b.label = e.getProperty ("label", {}).toString().toStdString();
            if (! b.target.empty())
                bindings.push_back (b);
        }
}

float valueFromNormalised (float lo, float hi, float n, bool logarithmic, int numChoices)
{
    n = juce::jlimit (0.0f, 1.0f, n);
    if (numChoices > 1)
        return (float) juce::jlimit (0, numChoices - 1, (int) std::floor (n * (float) numChoices));
    if (logarithmic && lo > 0.0f && hi > lo)
        return lo * std::pow (hi / lo, n);
    return lo + n * (hi - lo);
}

} // namespace gsp::midi
