#include "PluginParameters.h"

#include "amp/AmpSim.h"
#include "amp/CabinetSim.h"

#include <cmath>

namespace gsp::plugin
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

juce::ParameterID pid (const juce::String& id) { return { id, 1 }; }

juce::NormalisableRange<float> rangeFor (float min, float max, bool logarithmic)
{
    if (logarithmic && min > 0.0f && max > min)
        return { min, max,
                 [] (float s, float e, float x) { return s * std::pow (e / s, x); },
                 [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
                 nullptr };
    return { min, max };
}

std::unique_ptr<juce::RangedAudioParameter> makeFloat (const juce::String& id, const juce::String& name, float min, float max,
                                                       float def, const juce::String& unit, bool logarithmic = false)
{
    const int decimals = (max - min) <= 2.0f ? 2 : 1;
    auto attributes = juce::AudioParameterFloatAttributes()
                          .withLabel (unit)
                          .withStringFromValueFunction ([decimals] (float v, int) { return juce::String (v, decimals); });
    return std::make_unique<juce::AudioParameterFloat> (pid (id), name, rangeFor (min, max, logarithmic),
                                                        juce::jlimit (min, max, def), attributes);
}

std::unique_ptr<juce::RangedAudioParameter> makeChoice (const juce::String& id, const juce::String& name,
                                                        const juce::StringArray& choices, int def)
{
    return std::make_unique<juce::AudioParameterChoice> (pid (id), name, choices, juce::jlimit (0, choices.size() - 1, def));
}

std::unique_ptr<juce::RangedAudioParameter> makeBool (const juce::String& id, const juce::String& name, bool def)
{
    return std::make_unique<juce::AudioParameterBool> (pid (id), name, def);
}

float plainValue (const juce::RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }
} // namespace

void ParameterBridge::add (std::unique_ptr<juce::RangedAudioParameter> p, std::function<float()> get,
                           std::function<void (float)> set, bool isPedal)
{
    auto b = std::make_unique<Binding>();
    b->param = p.get();
    b->get = std::move (get);
    b->set = std::move (set);
    b->isPedal = isPedal;
    // the parameter starts at the engine's value, so nothing is applied on the first block
    p->setValue (p->convertTo0to1 (b->get()));
    b->lastHost = plainValue (*p);
    processor.addParameter (p.release());
    bindings.push_back (std::move (b));
}

ParameterBridge::ParameterBridge (juce::AudioProcessor& proc, SignalChain& chain, std::atomic<bool>& followHostTempo)
    : processor (proc)
{
    auto floatAtomic = [] (std::atomic<float>& a, float scale = 1.0f)
    {
        return std::pair<std::function<float()>, std::function<void (float)>> {
            [&a, scale] { return a.load() * scale; },
            [&a, scale] (float v) { a.store (v / scale); } }; // (v / 100 like the app's knobs, not v * 0.01)
    };
    auto boolAtomic = [] (std::atomic<bool>& a)
    {
        return std::pair<std::function<float()>, std::function<void (float)>> {
            [&a] { return a.load() ? 1.0f : 0.0f; },
            [&a] (float v) { a.store (v >= 0.5f); } };
    };
    auto intAtomic = [] (std::atomic<int>& a)
    {
        return std::pair<std::function<float()>, std::function<void (float)>> {
            [&a] { return (float) a.load(); },
            [&a] (float v) { a.store ((int) std::lround (v)); } };
    };
    auto addF = [this] (std::unique_ptr<juce::RangedAudioParameter> p, std::pair<std::function<float()>, std::function<void (float)>> gs)
    {
        add (std::move (p), std::move (gs.first), std::move (gs.second));
    };

    auto& amp = chain.getAmp();
    auto& cab = chain.getCabinet();
    const auto dot = juce::String::fromUTF8 (" · ");

    // ---- signal chain (same ranges as the app's knobs)
    addF (makeFloat ("inputGain", "Entrada" + dot + "Ganho", -24.0f, 24.0f, chain.inputGainDb, "dB"), floatAtomic (chain.inputGainDb));
    addF (makeBool ("gateOn", "Noise Gate" + dot + "Liga", chain.gateEnabled), boolAtomic (chain.gateEnabled));
    addF (makeFloat ("gateThreshold", "Noise Gate" + dot + "Limiar", -90.0f, -20.0f, chain.gateThresholdDb, "dB"), floatAtomic (chain.gateThresholdDb));

    addF (makeBool ("ampOn", "Amp" + dot + "Liga", chain.captureEnabled), boolAtomic (chain.captureEnabled));
    addF (makeChoice ("ampSource", "Amp" + dot + "Fonte", { "Captura NAM / AIDA-X", "Amplificador interno" }, chain.ampSource),
          intAtomic (chain.ampSource));
    {
        juce::StringArray names;
        for (int i = 0; i < amp::numVoicings(); ++i)
            names.add (utf8 (amp::voicing (i).name));
        addF (makeChoice ("ampModel", "Amp" + dot + "Modelo", names, amp.voicingIndex), intAtomic (amp.voicingIndex));
    }
    const std::pair<const char*, std::atomic<float>*> ampKnobs[] {
        { "Gain", &amp.gain }, { "Volume", &amp.volume }, { "Bass", &amp.bass }, { "Middle", &amp.middle },
        { "Treble", &amp.treble }, { "Presence", &amp.presence }, { "Master", &amp.master } };
    for (const auto& [name, value] : ampKnobs)
        addF (makeFloat (juce::String ("amp") + name, "Amp" + dot + juce::String (name).toUpperCase(), 0.0f, 10.0f, *value, ""),
              floatAtomic (*value));
    addF (makeFloat ("aida1", "Captura" + dot + "Param 1", 0.0f, 1.0f, chain.conditioning1, ""), floatAtomic (chain.conditioning1));
    addF (makeFloat ("aida2", "Captura" + dot + "Param 2", 0.0f, 1.0f, chain.conditioning2, ""), floatAtomic (chain.conditioning2));
    addF (makeBool ("normalise", "Captura" + dot + "Normalizar volume", chain.normaliseLoudness), boolAtomic (chain.normaliseLoudness));

    addF (makeBool ("cabOn", "Gabinete" + dot + "Liga", chain.irEnabled), boolAtomic (chain.irEnabled));
    addF (makeChoice ("cabMode", "Gabinete" + dot + "Modo", { "Simulado", "IR" }, chain.cabinetMode), intAtomic (chain.cabinetMode));
    {
        juce::StringArray cabs, mics;
        for (int i = 0; i < amp::numCabinets(); ++i)
            cabs.add (utf8 (amp::cabinet (i).name));
        for (int i = 0; i < amp::numMics(); ++i)
            mics.add (utf8 (amp::mic (i).name));
        addF (makeChoice ("cabType", "Gabinete" + dot + "Tipo", cabs, cab.cabinetIndex), intAtomic (cab.cabinetIndex));
        addF (makeChoice ("mic", "Gabinete" + dot + "Microfone", mics, cab.micIndex), intAtomic (cab.micIndex));
    }
    addF (makeFloat ("micPosition", "Gabinete" + dot + juce::String::fromUTF8 ("Posição"), 0.0f, 100.0f, cab.position * 100.0f, "%"),
          floatAtomic (cab.position, 100.0f));
    addF (makeFloat ("micDistance", "Gabinete" + dot + juce::String::fromUTF8 ("Distância"), 0.0f, 100.0f, cab.distance * 100.0f, "%"),
          floatAtomic (cab.distance, 100.0f));

    addF (makeFloat ("eqBass", "EQ" + dot + "Graves", -12.0f, 12.0f, chain.bassDb, "dB"), floatAtomic (chain.bassDb));
    addF (makeFloat ("eqMiddle", "EQ" + dot + juce::String::fromUTF8 ("Médios"), -12.0f, 12.0f, chain.middleDb, "dB"), floatAtomic (chain.middleDb));
    addF (makeFloat ("eqTreble", "EQ" + dot + "Agudos", -12.0f, 12.0f, chain.trebleDb, "dB"), floatAtomic (chain.trebleDb));
    addF (makeFloat ("output", juce::String::fromUTF8 ("Saída") + dot + "Volume", -40.0f, 12.0f, chain.outputGainDb, "dB"),
          floatAtomic (chain.outputGainDb));
    addF (makeBool ("hostTempo", "BPM da DAW", followHostTempo), boolAtomic (followHostTempo));

    // ---- pedals
    auto& board = chain.getPedalboard();
    for (int i = 0; i < board.size(); ++i)
    {
        auto& fx = board.pedal (i);
        const auto type = utf8 (fx.getTypeId());
        const auto pedalName = utf8 (fx.getName());
        add (makeBool (type + "_on", pedalName + dot + "Liga", fx.enabled),
             [&fx] { return fx.enabled.load() ? 1.0f : 0.0f; },
             [&fx] (float v) { fx.enabled = v >= 0.5f && fx.onBoard.load(); }, // a pedal taken off the board stays off
             true);
        for (int p = 0; p < fx.numParams(); ++p)
        {
            const auto& info = fx.getParams()[(size_t) p];
            const auto id = type + "_" + utf8 (info.id);
            const auto name = pedalName + dot + utf8 (info.name);
            std::unique_ptr<juce::RangedAudioParameter> param;
            if (! info.choices.empty())
            {
                juce::StringArray choices;
                for (const auto& c : info.choices)
                    choices.add (utf8 (c));
                param = makeChoice (id, name, choices, fx.choice (p));
            }
            else
            {
                param = makeFloat (id, name, info.min, info.max, fx.get (p), utf8 (info.unit), info.logarithmic);
            }
            add (std::move (param), [&fx, p] { return fx.get (p); }, [&fx, p] (float v) { fx.set (p, v); }, true);
        }
    }
}

bool ParameterBridge::applyHostChanges() noexcept
{
    bool pedals = false;
    for (auto& b : bindings)
    {
        const float v = plainValue (*b->param);
        if (juce::exactlyEqual (v, b->lastHost.load (std::memory_order_relaxed)))
            continue;
        b->lastHost.store (v, std::memory_order_relaxed);
        b->set (v);
        pedals = pedals || b->isPedal;
    }
    return pedals;
}

void ParameterBridge::pushEngineChanges()
{
    for (auto& b : bindings)
    {
        const auto& range = b->param->getNormalisableRange();
        const float tolerance = 1.0e-4f * (range.end - range.start);
        const float host = b->lastHost.load (std::memory_order_relaxed);
        if (std::abs (plainValue (*b->param) - host) > tolerance)
            continue; // the host changed it and the next block applies it: the host wins
        const float e = b->get();
        if (std::abs (e - host) <= tolerance)
            continue; // the engine has what the host last sent
        // changed outside the host (pedal pop-up, preset, MIDI): tell the host
        b->param->beginChangeGesture();
        b->param->setValueNotifyingHost (b->param->convertTo0to1 (e));
        b->param->endChangeGesture();
        b->lastHost.store (plainValue (*b->param), std::memory_order_relaxed);
    }
}

ParameterBridge::Binding* ParameterBridge::binding (const juce::String& id)
{
    for (auto& b : bindings)
        if (auto* withId = dynamic_cast<juce::HostedAudioProcessorParameter*> (b->param); withId != nullptr && withId->getParameterID() == id)
            return b.get();
    return nullptr;
}

void ParameterBridge::sendAllEngineValues()
{
    for (auto& b : bindings)
    {
        const float e = b->get();
        const auto& range = b->param->getNormalisableRange();
        if (std::abs (plainValue (*b->param) - e) > 1.0e-4f * (range.end - range.start))
        {
            b->param->beginChangeGesture();
            b->param->setValueNotifyingHost (b->param->convertTo0to1 (e));
            b->param->endChangeGesture();
        }
        b->lastHost.store (plainValue (*b->param), std::memory_order_relaxed);
    }
}

juce::RangedAudioParameter* ParameterBridge::find (const juce::String& id) const
{
    auto* b = const_cast<ParameterBridge*> (this)->binding (id);
    return b != nullptr ? b->param : nullptr;
}

void ParameterBridge::setFromUi (const juce::String& id, float plain)
{
    if (auto* p = find (id))
        setNormalisedFromUi (id, p->convertTo0to1 (plain));
}

void ParameterBridge::setNormalisedFromUi (const juce::String& id, float normalised)
{
    auto* b = binding (id);
    if (b == nullptr)
        return;
    auto* p = b->param;
    p->beginChangeGesture();
    p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
    p->endChangeGesture();
    // the engine (and so the UI) follows at once, not only at the next audio block
    b->set (plainValue (*p));
    b->lastHost.store (plainValue (*p), std::memory_order_relaxed);
}

} // namespace gsp::plugin
