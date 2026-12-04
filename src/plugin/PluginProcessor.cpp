#include "PluginProcessor.h"

#include "amp/AmpSim.h"
#include "amp/CabinetSim.h"

#include <cstring>

#if GSP_PLUGIN_EDITOR
 #include "PluginEditor.h"
#endif

namespace gsp::plugin
{
namespace
{
juce::String utf8 (const char* s) { return juce::String::fromUTF8 (s); }
} // namespace

// Settings shared by every instance of the plugin (capture library, favourites, default MIDI
// mappings, window size), next to the app's own settings. On first use the library,
// favourites and MIDI mappings are copied from the app, so both start the same.
struct SharedSettings
{
    SharedSettings()
    {
        file = std::make_unique<juce::PropertiesFile> (optionsFor ("Guitar Studio Pro Plugin"));
        if (! file->containsKey ("library"))
        {
            juce::PropertiesFile app (optionsFor ("Guitar Studio Pro"));
            for (const char* key : { "library", "favourites", "midi" })
                if (app.containsKey (key))
                    file->setValue (key, app.getValue (key));
            if (! file->containsKey ("library"))
                file->setValue ("library", juce::String());
            file->saveIfNeeded();
        }
    }

    static juce::PropertiesFile::Options optionsFor (const juce::String& name)
    {
        juce::PropertiesFile::Options options;
        options.applicationName = name;
        options.folderName = "Guitar Studio Pro";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        return options;
    }

    std::unique_ptr<juce::PropertiesFile> file;
};

juce::File PluginProcessor::presetFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("Guitar Studio Pro").getChildFile ("Pedaleiras");
}

PluginProcessor::PluginProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Entrada", juce::AudioChannelSet::stereo(), true)
                          .withOutput (utf8 ("Saída"), juce::AudioChannelSet::stereo(), true))
{
    parameters = std::make_unique<ParameterBridge> (*this, chain, followHostTempo);
    midiMap.fromVar (juce::JSON::parse (settings().getValue ("midi")));
    startTimerHz (30);
}

PluginProcessor::~PluginProcessor()
{
    stopTimer();
}

juce::PropertiesFile& PluginProcessor::settings() const { return *sharedSettings->file; }

// ============================================================================ audio
void PluginProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    bufferSize = juce::jmax (32, samplesPerBlock);
    monoIn.allocate ((size_t) bufferSize, true);
    outL.allocate ((size_t) bufferSize, true);
    outR.allocate ((size_t) bufferSize, true);
    chain.prepare (sampleRate, bufferSize);
}

void PluginProcessor::releaseResources() { chain.releaseResources(); }

bool PluginProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const auto monoOrStereo = [] (const juce::AudioChannelSet& s)
    { return s == juce::AudioChannelSet::mono() || s == juce::AudioChannelSet::stereo(); };
    return monoOrStereo (in) && monoOrStereo (out);
}

void PluginProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numIn = juce::jmin (getTotalNumInputChannels(), buffer.getNumChannels());
    const int numOut = juce::jmin (getTotalNumOutputChannels(), buffer.getNumChannels());

    // ---- DAW tempo
    bool tempoKnown = false;
    if (followHostTempo.load (std::memory_order_relaxed))
        if (auto* host = getPlayHead())
            if (const auto position = host->getPosition())
                if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 0.0)
                {
                    chain.getPedalboard().tempo().bpm = juce::jlimit (30.0, 300.0, *bpm);
                    tempoKnown = true;
                }
    hostTempoKnown.store (tempoKnown, std::memory_order_relaxed);

    // ---- parameters changed by the host
    if (parameters->applyHostChanges())
        pedalsTouchedByHost = true;

    // ---- MIDI: handed to the message thread (MIDI learn, presets...), not passed on
    for (const auto meta : midiMessages)
    {
        const auto m = meta.getMessage();
        if (m.isSysEx() || m.isMidiClock() || m.isActiveSense() || m.getRawDataSize() > 3)
            continue;
        const auto scope = midiFifo.write (1);
        if (scope.blockSize1 + scope.blockSize2 == 0)
            break; // queue full: the message thread is behind
        auto& slot = midiQueue[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)];
        slot.size = m.getRawDataSize();
        std::memcpy (slot.bytes, m.getRawData(), (size_t) slot.size);
    }
    midiMessages.clear();

    if (bufferSize == 0)
    {
        buffer.clear();
        return;
    }

    // ---- the chain: mono in (stereo inputs are summed), stereo out
    for (int start = 0; start < numSamples; start += bufferSize)
    {
        const int n = juce::jmin (bufferSize, numSamples - start);
        float* mono = monoIn.get();
        if (numIn <= 0)
            juce::FloatVectorOperations::clear (mono, n);
        else if (numIn == 1)
            juce::FloatVectorOperations::copy (mono, buffer.getReadPointer (0, start), n);
        else
        {
            juce::FloatVectorOperations::add (mono, buffer.getReadPointer (0, start), buffer.getReadPointer (1, start), n);
            juce::FloatVectorOperations::multiply (mono, 0.5f, n);
        }

        float* outs[] = { outL.get(), outR.get() };
        chain.process (mono, outs, 2, n);

        if (numOut >= 2)
        {
            buffer.copyFrom (0, start, outL.get(), n);
            buffer.copyFrom (1, start, outR.get(), n);
        }
        else if (numOut == 1)
        {
            buffer.copyFrom (0, start, outL.get(), n, 0.5f);
            buffer.addFrom (0, start, outR.get(), n, 0.5f);
        }
    }
    for (int c = juce::jmax (2, numOut); c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, numSamples);
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
#if GSP_PLUGIN_EDITOR
    return new PluginEditor (*this);
#else
    return new juce::GenericAudioProcessorEditor (*this); // tests: the processor without the app's widgets
#endif
}

// ============================================================================ message thread
void PluginProcessor::timerCallback() { runMessageThreadWork(); }

void PluginProcessor::runMessageThreadWork()
{
    // MIDI that arrived on the track
    for (;;)
    {
        RawMidi raw;
        {
            const auto scope = midiFifo.read (1);
            if (scope.blockSize1 + scope.blockSize2 == 0)
                break;
            raw = midiQueue[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)];
        }
        if (raw.size > 0)
            handleMidi (juce::MidiMessage (raw.bytes, raw.size));
    }

    {
        const juce::ScopedLock lock (stateLock);
        parameters->pushEngineChanges();
    }
    if (pedalsTouchedByHost.exchange (false))
        ++uiChanges;
    chain.collectGarbage();
}

bool PluginProcessor::loadCapture (const juce::File& file, juce::String& error)
{
    if (! chain.loadCapture (file, error))
        return false;
    {
        const juce::ScopedLock lock (stateLock);
        captureFile = file;
    }
    // loading a capture means: play the capture
    parameters->setFromUi ("ampSource", (float) SignalChain::sourceCapture);
    ++uiChanges;
    return true;
}

bool PluginProcessor::loadImpulseResponse (const juce::File& file, juce::String& error)
{
    if (! chain.loadImpulseResponse (file, error))
        return false;
    {
        const juce::ScopedLock lock (stateLock);
        irFile = file;
    }
    parameters->setFromUi ("cabMode", (float) SignalChain::cabinetImpulseResponse);
    ++uiChanges;
    return true;
}

void PluginProcessor::clearImpulseResponse()
{
    chain.clearImpulseResponse();
    {
        const juce::ScopedLock lock (stateLock);
        irFile = juce::File();
    }
    ++uiChanges;
}

// ============================================================================ board state
// Same format as the app's pedaleiras (MainComponent::boardStateVar), so presets made in
// either one load in the other.
juce::var PluginProcessor::boardState() const
{
    auto& c = const_cast<SignalChain&> (chain);
    auto& a = c.getAmp();
    auto& cab = c.getCabinet();

    auto* amp = new juce::DynamicObject();
    amp->setProperty ("source", c.ampSource.load() == SignalChain::sourceAmpModel ? "amp" : "capture");
    amp->setProperty ("model", juce::String (amp::voicing (a.voicingIndex.load()).id));
    amp->setProperty ("gain", a.gain.load());
    amp->setProperty ("volume", a.volume.load());
    amp->setProperty ("bass", a.bass.load());
    amp->setProperty ("middle", a.middle.load());
    amp->setProperty ("treble", a.treble.load());
    amp->setProperty ("presence", a.presence.load());
    amp->setProperty ("master", a.master.load());
    amp->setProperty ("cabinetMode", c.cabinetMode.load() == SignalChain::cabinetImpulseResponse ? "ir" : "simulated");
    amp->setProperty ("cabinet", juce::String (amp::cabinet (cab.cabinetIndex.load()).id));
    amp->setProperty ("mic", juce::String (amp::mic (cab.micIndex.load()).id));
    amp->setProperty ("micPosition", cab.position.load() * 100.0f);
    amp->setProperty ("micDistance", cab.distance.load() * 100.0f);

    auto* o = new juce::DynamicObject();
    o->setProperty ("pedalboard", c.getPedalboard().toVar());
    o->setProperty ("amp", juce::var (amp));
    {
        const juce::ScopedLock lock (stateLock);
        o->setProperty ("capture", captureFile.getFullPathName());
        o->setProperty ("ir", irFile.getFullPathName());
    }
    o->setProperty ("captureOn", c.captureEnabled.load());
    o->setProperty ("irOn", c.irEnabled.load());
    o->setProperty ("normalise", c.normaliseLoudness.load());
    o->setProperty ("gateOn", c.gateEnabled.load());
    o->setProperty ("gateThreshold", c.gateThresholdDb.load());
    o->setProperty ("bass", c.bassDb.load());
    o->setProperty ("middle", c.middleDb.load());
    o->setProperty ("treble", c.trebleDb.load());
    o->setProperty ("outputGain", c.outputGainDb.load());
    return juce::var (o);
}

void PluginProcessor::applyBoardState (const juce::var& st)
{
    if (! st.isObject())
        return;

    const juce::File capture (st["capture"].toString()), ir (st["ir"].toString());
    juce::String error;
    if (capture.existsAsFile() && capture != getCaptureFile() && chain.loadCapture (capture, error))
    {
        const juce::ScopedLock lock (stateLock);
        captureFile = capture;
    }
    if (ir.existsAsFile() && ir != getImpulseResponseFile() && chain.loadImpulseResponse (ir, error))
    {
        const juce::ScopedLock lock (stateLock);
        irFile = ir;
    }

    auto flag = [&] (const char* key, std::atomic<bool>& target)
    {
        if (st.hasProperty (key))
            target = (bool) st[key];
    };
    flag ("captureOn", chain.captureEnabled);
    flag ("irOn", chain.irEnabled);
    flag ("gateOn", chain.gateEnabled);
    flag ("normalise", chain.normaliseLoudness);

    auto num = [&] (const char* key, std::atomic<float>& target, float min, float max)
    {
        if (st.hasProperty (key))
            target = juce::jlimit (min, max, (float) (double) st[key]);
    };
    num ("gateThreshold", chain.gateThresholdDb, -90.0f, -20.0f);
    num ("bass", chain.bassDb, -12.0f, 12.0f);
    num ("middle", chain.middleDb, -12.0f, 12.0f);
    num ("treble", chain.trebleDb, -12.0f, 12.0f);
    num ("outputGain", chain.outputGainDb, -40.0f, 12.0f);

    if (const auto& a = st["amp"]; a.isObject())
    {
        auto& amp = chain.getAmp();
        auto& cab = chain.getCabinet();
        const auto ampNum = [&] (const char* key, std::atomic<float>& target, float max, float divisor)
        {
            if (! a.hasProperty (key))
                return;
            target = juce::jlimit (0.0f, max, (float) (double) a[key]) / divisor;
        };
        ampNum ("gain", amp.gain, 10.0f, 1.0f);
        ampNum ("volume", amp.volume, 10.0f, 1.0f);
        ampNum ("bass", amp.bass, 10.0f, 1.0f);
        ampNum ("middle", amp.middle, 10.0f, 1.0f);
        ampNum ("treble", amp.treble, 10.0f, 1.0f);
        ampNum ("presence", amp.presence, 10.0f, 1.0f);
        ampNum ("master", amp.master, 10.0f, 1.0f);
        ampNum ("micPosition", cab.position, 100.0f, 100.0f); // percent, like the app's knobs
        ampNum ("micDistance", cab.distance, 100.0f, 100.0f);
        if (const int v = amp::voicingIndexForId (a["model"].toString()); v >= 0)
            amp.voicingIndex = v;
        if (const int c = amp::cabinetIndexForId (a["cabinet"].toString().toRawUTF8()); c >= 0)
            cab.cabinetIndex = c;
        if (const int m = amp::micIndexForId (a["mic"].toString().toRawUTF8()); m >= 0)
            cab.micIndex = m;
        chain.ampSource = a["source"].toString() == "amp" ? SignalChain::sourceAmpModel : SignalChain::sourceCapture;
        chain.cabinetMode = a["cabinetMode"].toString() == "ir" ? SignalChain::cabinetImpulseResponse : SignalChain::cabinetSimulated;
    }

    if (st["pedalboard"].isObject())
        chain.getPedalboard().fromVar (st["pedalboard"]);

    {
        // the DAW sees the new values right away (and a pending automation value doesn't undo them)
        const juce::ScopedLock lock (stateLock);
        parameters->sendAllEngineValues();
    }
    ++structureChanges;
    ++uiChanges;
}

// ============================================================================ DAW project
void PluginProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    // values the host set since the last audio block (or with the transport stopped)
    if (parameters->applyHostChanges())
        pedalsTouchedByHost = true;

    auto* o = new juce::DynamicObject();
    o->setProperty ("format", "guitar-studio-pro-plugin");
    o->setProperty ("version", 1);
    o->setProperty ("board", boardState());
    o->setProperty ("inputGain", chain.inputGainDb.load());
    o->setProperty ("aida1", chain.conditioning1.load());
    o->setProperty ("aida2", chain.conditioning2.load());
    o->setProperty ("hostTempo", followHostTempo.load());
    {
        const juce::ScopedLock lock (stateLock);
        o->setProperty ("preset", currentPreset);
        o->setProperty ("midi", midiMap.toVar());
    }
    juce::MemoryOutputStream out (dest, false);
    out << juce::JSON::toString (juce::var (o), true);
}

void PluginProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto st = juce::JSON::parse (juce::String::fromUTF8 (static_cast<const char*> (data), sizeInBytes));
    if (! st.isObject() || st["format"].toString() != "guitar-studio-pro-plugin")
        return;

    if (st.hasProperty ("inputGain"))
        chain.inputGainDb = juce::jlimit (-24.0f, 24.0f, (float) (double) st["inputGain"]);
    if (st.hasProperty ("aida1"))
        chain.conditioning1 = juce::jlimit (0.0f, 1.0f, (float) (double) st["aida1"]);
    if (st.hasProperty ("aida2"))
        chain.conditioning2 = juce::jlimit (0.0f, 1.0f, (float) (double) st["aida2"]);
    if (st.hasProperty ("hostTempo"))
        followHostTempo = (bool) st["hostTempo"];
    {
        const juce::ScopedLock lock (stateLock);
        currentPreset = st["preset"].toString();
        if (st["midi"].isObject())
            midiMap.fromVar (st["midi"]);
    }
    applyBoardState (st["board"]);
}

// ============================================================================ presets
bool PluginProcessor::loadPreset (const juce::String& name)
{
    const auto state = presets.load (name);
    if (! state.isObject())
        return false;
    applyBoardState (state);
    {
        const juce::ScopedLock lock (stateLock);
        currentPreset = name;
    }
    ++uiChanges;
    return true;
}

bool PluginProcessor::savePreset (const juce::String& rawName, juce::String& error)
{
    const auto name = PresetStore::sanitise (rawName);
    if (! presets.save (name, boardState(), error))
        return false;
    {
        const juce::ScopedLock lock (stateLock);
        currentPreset = name;
    }
    ++uiChanges;
    return true;
}

bool PluginProcessor::deletePreset (const juce::String& name)
{
    if (! presets.remove (name))
        return false;
    {
        const juce::ScopedLock lock (stateLock);
        if (currentPreset == name)
            currentPreset.clear();
    }
    ++uiChanges;
    return true;
}

bool PluginProcessor::loadPresetAt (int index)
{
    const auto names = presets.names();
    if (index < 0 || index >= names.size())
    {
        showBanner (utf8 ("MIDI: não existe a pedaleira ") + juce::String (index + 1) + utf8 (" (há ") + juce::String (names.size()) + " salvas).");
        return false;
    }
    if (! loadPreset (names[index]))
        return false;
    showBanner (utf8 ("Pedaleira: ") + names[index]);
    return true;
}

void PluginProcessor::stepPreset (int delta)
{
    const auto names = presets.names();
    const int n = names.size();
    if (n == 0)
        return;
    const int cur = names.indexOf (getCurrentPreset());
    loadPresetAt (cur < 0 ? (delta > 0 ? 0 : n - 1) : (cur + delta + n) % n);
}

// ============================================================================ tempo
void PluginProcessor::setBpm (double bpm)
{
    if (bpm < 30.0 || bpm > 300.0)
        return;
    chain.getPedalboard().tempo().bpm = bpm;
    ++uiChanges;
}

void PluginProcessor::tap()
{
    const double bpm = tapTempo.tap (juce::Time::getMillisecondCounterHiRes() * 0.001);
    if (bpm > 0.0)
        setBpm (bpm);
}

// ============================================================================ MIDI
void PluginProcessor::handleMidi (const juce::MidiMessage& m)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    midiLastMessage = now;
    bool learned = false;
    std::vector<midi::Action> actions;
    juce::String learnedText;
    {
        const juce::ScopedLock lock (stateLock);
        const auto label = midiMap.learningLabel();
        actions = midiMap.handle (m, now, &learned);
        if (learned)
            learnedText = utf8 ("MIDI: \"") + utf8 (label.c_str()) + utf8 ("\" = ") + midiMap.getBindings().back().sourceText();
    }
    if (learned)
    {
        showBanner (learnedText);
        midiMapChanged();
        return;
    }
    for (const auto& a : actions)
        applyMidiAction (a);
}

void PluginProcessor::applyMidiAction (const midi::Action& a)
{
    using T = midi::Action::Type;
    if (a.type == T::program)
    {
        loadPresetAt ((int) a.value);
        return;
    }
    const juce::String target (a.target);

    auto setParameter = [&] (const juce::String& id)
    {
        auto* p = parameters->find (id);
        if (p == nullptr)
            return;
        if (dynamic_cast<juce::AudioParameterBool*> (p) != nullptr)
        {
            const bool current = p->getValue() >= 0.5f;
            const bool on = a.type == T::toggle ? ! current : a.value >= 0.5f;
            parameters->setNormalisedFromUi (id, on ? 1.0f : 0.0f);
        }
        else if (a.type == T::set)
        {
            parameters->setNormalisedFromUi (id, a.value);
        }
        ++uiChanges;
    };

    if (target.startsWith ("fx:"))
    {
        const auto parts = juce::StringArray::fromTokens (target, ":", "");
        if (parts.size() != 3)
            return;
        auto& board = chain.getPedalboard();
        const int idx = board.indexOfType (parts[1].toStdString());
        if (idx < 0)
            return;
        if (parts[2] == "on" && ! board.pedal (idx).onBoard.load())
            return; // a pedal taken off the board stays off
        setParameter (parts[1] + "_" + parts[2]);
        return;
    }
    if (target.startsWith ("ui:"))
    {
        setParameter (target.fromFirstOccurrenceOf ("ui:", false, false));
        return;
    }
    if (target == "cmd:tap") tap();
    else if (target == "cmd:tuner") setTunerOn (! isTunerOn());
    else if (target == "cmd:presetNext") stepPreset (1);
    else if (target == "cmd:presetPrev") stepPreset (-1);
}

void PluginProcessor::startMidiLearn (const juce::String& target, midi::Kind kind, const juce::String& label)
{
    const juce::ScopedLock lock (stateLock);
    midiMap.startLearning (target.toStdString(), kind, label.toStdString());
}

void PluginProcessor::midiMapChanged()
{
    juce::String json;
    {
        const juce::ScopedLock lock (stateLock);
        json = juce::JSON::toString (midiMap.toVar(), true);
    }
    // new instances start with the latest mappings
    settings().setValue ("midi", json);
    settings().saveIfNeeded();
    ++uiChanges;
}

void PluginProcessor::showBanner (const juce::String& text)
{
    bannerText = text;
    ++bannerSerial;
}

// ============================================================================ shared settings
juce::File PluginProcessor::getLibraryFolder() const { return juce::File (settings().getValue ("library")); }
void PluginProcessor::setLibraryFolder (const juce::File& f) { settings().setValue ("library", f.getFullPathName()); saveSettings(); }
juce::StringArray PluginProcessor::getFavourites() const
{
    auto list = juce::StringArray::fromLines (settings().getValue ("favourites"));
    list.removeEmptyStrings();
    return list;
}
void PluginProcessor::setFavourites (const juce::StringArray& f) { settings().setValue ("favourites", f.joinIntoString ("\n")); saveSettings(); }
float PluginProcessor::getEditorScale() const { return (float) settings().getDoubleValue ("editorScale", 0.8); }
void PluginProcessor::setEditorScale (float s) { settings().setValue ("editorScale", s); saveSettings(); }
void PluginProcessor::saveSettings() { settings().saveIfNeeded(); }

} // namespace gsp::plugin
