#include "PluginEditor.h"

#include "amp/AmpSim.h"
#include "amp/CabinetSim.h"

namespace gsp::plugin
{
using namespace gsp::ui;

namespace
{
void row (juce::Rectangle<int> r, std::initializer_list<juce::Component*> items)
{
    const int w = r.getWidth() / (int) items.size();
    for (auto* c : items)
        c->setBounds (r.removeFromLeft (w).reduced (2));
}

// The MIDI window, shown over the plugin (a separate window could outlive the plugin).
class MidiOverlay final : public juce::Component
{
public:
    MidiOverlay (midi::MidiMap& map, const juce::StringArray& presets) : panel (map, presets, true)
    {
        addAndMakeVisible (panel);
        closeButton.onClick = [this] { if (onClose) onClose(); };
        addAndMakeVisible (closeButton);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.6f));
        g.setColour (colours::panelEdge);
        g.drawRect (panel.getBounds().expanded (1), 1);
    }
    void resized() override
    {
        panel.setBounds (getLocalBounds().withSizeKeepingCentre (panel.getWidth(), panel.getHeight()));
        closeButton.setBounds (panel.getRight() - 96, panel.getY() + 10, 84, 26);
    }
    MidiPanel panel;
    juce::TextButton closeButton { "Fechar" };
    std::function<void()> onClose;
};
} // namespace

// ============================================================================ Content
class PluginEditor::Content final : public juce::Component
{
public:
    explicit Content (PluginProcessor& p) : processor (p), chain (p.getChain())
    {
        setLookAndFeel (&lookAndFeel);

        // ---------------- header
        appTitle.setText ("GUITAR STUDIO PRO", juce::dontSendNotification);
        appTitle.setFont (juce::FontOptions (21.0f, juce::Font::bold));
        appTitle.setColour (juce::Label::textColourId, colours::accent);
        addAndMakeVisible (appTitle);
        infoLabel.setColour (juce::Label::textColourId, colours::textDim);
        infoLabel.setFont (juce::FontOptions (10.5f));
        addAndMakeVisible (infoLabel);

        presetSelect.setTextWhenNothingSelected ("Pedaleira: (sem nome)");
        presetSelect.setTooltip (utf8 ("Pedaleiras salvas (as mesmas do aplicativo): amp, gabinete, pedais e ordem"));
        presetSelect.onChange = [this]
        {
            if (presetSelect.getSelectedId() > 0)
                processor.loadPreset (presetSelect.getText());
        };
        addAndMakeVisible (presetSelect);
        savePresetButton.setTooltip (utf8 ("Salvar a pedaleira atual com um nome"));
        savePresetButton.onClick = [this] { savePresetAs(); };
        addAndMakeVisible (savePresetButton);
        deletePresetButton.setTooltip ("Excluir a pedaleira selecionada");
        deletePresetButton.onClick = [this] { deleteCurrentPreset(); };
        addAndMakeVisible (deletePresetButton);

        tapButton.setTooltip (utf8 ("Toque no ritmo (ou aperte T) para definir o BPM dos delays e modulações"));
        tapButton.onClick = [this] { processor.tap(); };
        tapButton.setColour (juce::TextButton::buttonColourId, colours::accent.darker (0.3f));
        tapButton.setColour (juce::TextButton::textColourOffId, colours::background);
        addAndMakeVisible (tapButton);
        bpmLabel.setJustificationType (juce::Justification::centred);
        bpmLabel.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        bpmLabel.setColour (juce::Label::textColourId, colours::accent);
        bpmLabel.onTextChange = [this] { processor.setBpm (bpmLabel.getText().retainCharacters ("0123456789.").getDoubleValue()); };
        addAndMakeVisible (bpmLabel);
        hostTempo.setTooltip (utf8 ("Ligado: delays e modulações em TAP seguem o andamento do projeto da DAW"));
        attach (hostTempo, "hostTempo");
        addAndMakeVisible (hostTempo);

        midiButton.setTooltip (utf8 ("Controle MIDI: comandos e controles mapeados (botão direito num knob ou pedal para mapear)"));
        midiButton.onClick = [this] { showMidiPanel(); };
        addAndMakeVisible (midiButton);

        tuner.onActiveChanged = [this] (bool on) { processor.setTunerOn (on); };
        addAndMakeVisible (tuner);
        tunerBuffer.assign (4096, 0.0f);

        // ---------------- rack
        addAndMakeVisible (inputPanel);
        inputPanel.addAndMakeVisible (inputGain);
        inputPanel.addAndMakeVisible (inputMeter);
        attach (inputGain, "inputGain");

        addAndMakeVisible (gatePanel);
        gatePanel.addAndMakeVisible (gateThreshold);
        attach (gateThreshold, "gateThreshold");
        attach (gatePanel.bypass, "gateOn");

        // amp head
        addAndMakeVisible (capturePanel);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &loadCaptureButton, &prevCapture, &nextCapture,
                                                                            &captureName, &captureInfo, &normalise,
                                                                            &aidaKnob1, &aidaKnob2, &ampSourceSelect, &voicingInfo })
            capturePanel.addAndMakeVisible (c);
        attach (capturePanel.bypass, "ampOn");
        loadCaptureButton.onClick = [this] { chooseCapture(); };
        prevCapture.onClick = [this] { browser.step (-1); };
        nextCapture.onClick = [this] { browser.step (+1); };
        captureName.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        captureInfo.setFont (juce::FontOptions (12.0f));
        attach (normalise, "normalise");
        attach (aidaKnob1, "aida1");
        attach (aidaKnob2, "aida2");

        ampSourceSelect.addItem ("Captura NAM / AIDA-X", 1);
        ampSourceSelect.addItem ("Amplificador interno", 2);
        attach (ampSourceSelect, "ampSource");
        for (int i = 0; i < amp::numVoicings(); ++i)
            voicingSelect.addItem (utf8 (amp::voicing (i).name), i + 1);
        attach (voicingSelect, "ampModel");
        capturePanel.addChildComponent (voicingSelect);
        voicingInfo.setFont (juce::FontOptions (13.0f));
        const std::pair<Knob*, const char*> ampKnobs[] { { &ampGain, "ampGain" }, { &ampVolume, "ampVolume" }, { &ampBass, "ampBass" },
                                                         { &ampMiddle, "ampMiddle" }, { &ampTreble, "ampTreble" },
                                                         { &ampPresence, "ampPresence" }, { &ampMaster, "ampMaster" } };
        for (const auto& [k, id] : ampKnobs)
        {
            capturePanel.addChildComponent (*k);
            attach (*k, id);
            k->slider.setNumDecimalPlacesToDisplay (1);
        }

        // cabinet
        addAndMakeVisible (cabPanel);
        attach (cabPanel.bypass, "cabOn");
        for (juce::Component* c : std::initializer_list<juce::Component*> { &cabModeSelect, &loadIrButton, &clearIrButton, &irName })
            cabPanel.addAndMakeVisible (c);
        loadIrButton.onClick = [this] { chooseImpulseResponse(); };
        clearIrButton.onClick = [this] { processor.clearImpulseResponse(); };
        cabModeSelect.addItem ("Simulado (alto-falante + microfone)", 1);
        cabModeSelect.addItem ("IR (arquivo .wav)", 2);
        attach (cabModeSelect, "cabMode");
        for (int i = 0; i < amp::numCabinets(); ++i)
            cabTypeSelect.addItem (utf8 (amp::cabinet (i).name), i + 1);
        for (int i = 0; i < amp::numMics(); ++i)
            micSelect.addItem ("Microfone " + utf8 (amp::mic (i).name), i + 1);
        attach (cabTypeSelect, "cabType");
        attach (micSelect, "mic");
        attach (micPosition, "micPosition");
        attach (micDistance, "micDistance");
        micPosition.slider.setTooltip (utf8 ("0% = centro do cone (mais brilho), 100% = borda (mais escuro)"));
        micDistance.slider.setTooltip (utf8 ("0% = colado na tela, 100% = afastado (menos graves, reflexão do chão)"));
        for (juce::Component* c : std::initializer_list<juce::Component*> { &cabTypeSelect, &micSelect, &micPosition, &micDistance })
            cabPanel.addChildComponent (c);

        addAndMakeVisible (eqPanel);
        for (auto* k : { &bass, &middle, &treble })
            eqPanel.addAndMakeVisible (*k);
        attach (bass, "eqBass");
        attach (middle, "eqMiddle");
        attach (treble, "eqTreble");

        addAndMakeVisible (outputPanel);
        outputPanel.addAndMakeVisible (outputGain);
        outputPanel.addAndMakeVisible (outputMeter);
        attach (outputGain, "output");

        // realistic looks (as in the app)
        capturePanel.setLook (ModulePanel::Look::AmpHead);
        cabPanel.setLook (ModulePanel::Look::Cabinet);
        const auto ampInk = juce::Colour (0xff2b2010);
        for (auto* k : { &ampGain, &ampVolume, &ampBass, &ampMiddle, &ampTreble, &ampPresence, &ampMaster, &aidaKnob1, &aidaKnob2 })
        {
            k->setPanelStyle (&chickenLook, ampInk);
            k->label.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        }
        for (auto* k : { &inputGain, &gateThreshold, &bass, &middle, &treble, &outputGain })
            k->setPanelStyle (&pedalKnobLook, colours::text, "silver");
        for (auto* k : { &micPosition, &micDistance })
            k->setPanelStyle (&pedalKnobLook, juce::Colour (0xffefe3c0), "black");
        for (auto* l : { &captureName, &captureInfo })
            l->setColour (juce::Label::textColourId, ampInk);
        normalise.setColour (juce::ToggleButton::textColourId, ampInk);
        normalise.setColour (juce::ToggleButton::tickDisabledColourId, ampInk);
        voicingInfo.setColour (juce::Label::textColourId, juce::Colour (0xffd8c9a8));
        irName.setColour (juce::Label::textColourId, juce::Colour (0xffefe3c0));
        for (auto* b : { &ampSourceSelect, &voicingSelect, &cabModeSelect, &cabTypeSelect, &micSelect })
        {
            b->setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xcc15110e));
            b->setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff5a4a3a));
            b->setColour (juce::ComboBox::textColourId, juce::Colour (0xffefe3c0));
        }

        // ---------------- pedalboard: edits the engine directly; the processor tells the DAW
        addAndMakeVisible (pedalboardView);
        pedalboardView.onChanged = [this]
        {
            processor.updateHostDisplay (juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
        };

        // ---------------- capture library
        addAndMakeVisible (browser);
        browser.setFavourites (processor.getFavourites());
        if (const auto lib = processor.getLibraryFolder(); lib.isDirectory())
            browser.setLibraryFolder (lib);
        browser.onLoad = [this] (const juce::File& f) { loadCapture (f); };
        browser.onChooseFolder = [this] { chooseLibraryFolder(); };
        browser.onFavouritesChanged = [this] { processor.setFavourites (browser.getFavourites()); };

        // ---------------- MIDI learn (right-click on knobs, pedals and LEDs)
        const auto dot = juce::String::fromUTF8 (" · ");
        const std::tuple<Knob*, const char*, juce::String> knobTags[] {
            { &inputGain, "inputGain", "ENTRADA" + dot + "GANHO" },
            { &gateThreshold, "gateThreshold", "NOISE GATE" + dot + "LIMIAR" },
            { &aidaKnob1, "aida1", "CAPTURA" + dot + "PARAM 1" },
            { &aidaKnob2, "aida2", "CAPTURA" + dot + "PARAM 2" },
            { &ampGain, "ampGain", "AMP" + dot + "GAIN" },
            { &ampVolume, "ampVolume", "AMP" + dot + "VOLUME" },
            { &ampBass, "ampBass", "AMP" + dot + "BASS" },
            { &ampMiddle, "ampMiddle", "AMP" + dot + "MIDDLE" },
            { &ampTreble, "ampTreble", "AMP" + dot + "TREBLE" },
            { &ampPresence, "ampPresence", "AMP" + dot + "PRESENCE" },
            { &ampMaster, "ampMaster", "AMP" + dot + "MASTER" },
            { &micPosition, "micPosition", "GABINETE" + dot + utf8 ("POSIÇÃO") },
            { &micDistance, "micDistance", "GABINETE" + dot + utf8 ("DISTÂNCIA") },
            { &bass, "eqBass", "EQUALIZADOR" + dot + "GRAVES" },
            { &middle, "eqMiddle", "EQUALIZADOR" + dot + utf8 ("MÉDIOS") },
            { &treble, "eqTreble", "EQUALIZADOR" + dot + "AGUDOS" },
            { &outputGain, "output", utf8 ("SAÍDA") + dot + "VOLUME" } };
        for (const auto& [k, key, label] : knobTags)
            tagMidi (*k, juce::String ("ui:") + key, midi::Kind::continuous, label);
        tagMidi (gatePanel.bypass, "ui:gateOn", midi::Kind::toggle, "NOISE GATE" + dot + "liga/desliga");
        tagMidi (capturePanel.bypass, "ui:ampOn", midi::Kind::toggle, "AMP" + dot + "liga/desliga");
        tagMidi (cabPanel.bypass, "ui:cabOn", midi::Kind::toggle, "GABINETE" + dot + "liga/desliga");

        midiMouse.onLearn = [this] (const juce::String& t, midi::Kind k, const juce::String& l) { startMidiLearn (t, k, l); };
        midiMouse.onForget = [this] (const juce::String& t)
        {
            {
                processor.getMidiMap().remove (t.toStdString());
            }
            processor.midiMapChanged();
        };
        midiMouse.describe = [this] (const juce::String& t)
        {
            if (const auto* b = processor.getMidiMap().bindingFor (t.toStdString()))
                return b->sourceText();
            return juce::String();
        };
        addMouseListener (&midiMouse, true);

        banner.setJustificationType (juce::Justification::centred);
        banner.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        banner.setColour (juce::Label::backgroundColourId, colours::accent);
        banner.setColour (juce::Label::textColourId, juce::Colours::black);
        addChildComponent (banner);

        processor.getBanner (bannerSerial); // only new texts are shown
        refreshAll (true);
    }

    ~Content() override
    {
        removeMouseListener (&midiMouse);
        midiOverlay.reset();
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::background);
        g.setColour (colours::panelEdge);
        const juce::Component* modules[] = { &inputPanel, &gatePanel, &capturePanel, &cabPanel, &eqPanel, &outputPanel };
        for (int i = 0; i + 1 < 6; ++i)
        {
            const auto a = modules[i]->getBounds(), b = modules[i + 1]->getBounds();
            const float y = (float) a.getCentreY();
            juce::Path arrow;
            arrow.addArrow ({ (float) a.getRight() + 1.0f, y, (float) b.getX() - 1.0f, y }, 2.0f, 8.0f, 6.0f);
            g.fillPath (arrow);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);

        auto header = r.removeFromTop (44);
        {
            auto titleArea = header.removeFromLeft (300);
            appTitle.setBounds (titleArea.removeFromTop (26));
            infoLabel.setBounds (titleArea);
        }
        header.removeFromLeft (8);
        presetSelect.setBounds (header.removeFromLeft (230).reduced (0, 7));
        header.removeFromLeft (6);
        savePresetButton.setBounds (header.removeFromLeft (70).reduced (0, 7));
        header.removeFromLeft (4);
        deletePresetButton.setBounds (header.removeFromLeft (70).reduced (0, 7));
        hostTempo.setBounds (header.removeFromRight (110).reduced (0, 7));
        header.removeFromRight (4);
        bpmLabel.setBounds (header.removeFromRight (84).reduced (0, 7));
        tapButton.setBounds (header.removeFromRight (56).reduced (0, 7));
        header.removeFromRight (10);
        midiButton.setBounds (header.removeFromRight (56).reduced (0, 7));
        header.removeFromRight (8);
        tuner.setBounds (header.removeFromRight (juce::jmin (240, header.getWidth())).reduced (0, 4));

        r.removeFromTop (10);
        auto chainRow = r.removeFromTop (240);
        const int gap = 10;
        auto take = [&] (int w) { auto b = chainRow.removeFromLeft (w); chainRow.removeFromLeft (gap); return b; };
        inputPanel.setBounds (take (104));
        gatePanel.setBounds (take (110));
        outputPanel.setBounds (chainRow.removeFromRight (104));
        chainRow.removeFromRight (gap);
        eqPanel.setBounds (chainRow.removeFromRight (190));
        chainRow.removeFromRight (gap);
        cabPanel.setBounds (chainRow.removeFromRight (250));
        chainRow.removeFromRight (gap);
        capturePanel.setBounds (chainRow);

        {
            auto b = inputPanel.getLocalBounds().reduced (10).withTrimmedTop (24);
            inputMeter.setBounds (b.removeFromRight (12).reduced (0, 6));
            inputGain.setBounds (b.withSizeKeepingCentre (b.getWidth(), 112));
        }
        {
            auto b = gatePanel.getLocalBounds().reduced (10).withTrimmedTop (24);
            gateThreshold.setBounds (b.withSizeKeepingCentre (b.getWidth(), 112));
        }
        {
            auto b = eqPanel.getLocalBounds().reduced (10).withTrimmedTop (24);
            row (b.withSizeKeepingCentre (b.getWidth(), 112), { &bass, &middle, &treble });
        }
        {
            auto b = outputPanel.getLocalBounds().reduced (10).withTrimmedTop (24);
            outputMeter.setBounds (b.removeFromRight (12).reduced (0, 6));
            outputGain.setBounds (b.withSizeKeepingCentre (b.getWidth(), 112));
        }

        // amp head: selectors on the grill, controls on the gold panel
        {
            auto grill = capturePanel.getLocalBounds().reduced (24, 14).withTrimmedTop (18);
            grill = grill.removeFromTop ((int) (capturePanel.getHeight() * 0.40f) - 30);
            auto left = grill.removeFromLeft ((int) (grill.getWidth() * 0.42f));
            ampSourceSelect.setBounds (left.removeFromTop (24));
            left.removeFromTop (4);
            voicingSelect.setBounds (left.removeFromTop (24));
            voicingInfo.setBounds (grill.withTrimmedTop (grill.getHeight() - 18).translated (0, 4));

            auto panel = capturePanel.controlPanelArea().reduced (6, 4);
            panel.removeFromLeft (42); // pilot light
            {
                auto knobs = panel;
                const int w = knobs.getWidth() / 7;
                for (auto* k : { &ampGain, &ampVolume, &ampBass, &ampMiddle, &ampTreble, &ampPresence, &ampMaster })
                    k->setBounds (knobs.removeFromLeft (w));
            }
            auto cap = panel;
            auto buttons = cap.removeFromTop (26);
            loadCaptureButton.setBounds (buttons.removeFromLeft (170));
            buttons.removeFromLeft (6);
            prevCapture.setBounds (buttons.removeFromLeft (30));
            buttons.removeFromLeft (4);
            nextCapture.setBounds (buttons.removeFromLeft (30));
            cap.removeFromTop (4);
            auto text = cap.removeFromLeft (juce::jmin (cap.getWidth() - 180, 380));
            captureName.setBounds (text.removeFromTop (24));
            captureInfo.setBounds (text.removeFromTop (18));
            normalise.setBounds (text.removeFromTop (24));
            aidaKnob1.setBounds (cap.removeFromLeft (90));
            aidaKnob2.setBounds (cap.removeFromLeft (90));
        }

        // cabinet: controls over the grill cloth
        {
            auto b = cabPanel.getLocalBounds().reduced (24, 14).withTrimmedTop (18);
            cabModeSelect.setBounds (b.removeFromTop (24));
            b.removeFromTop (6);
            auto ir = b;
            loadIrButton.setBounds (ir.removeFromTop (28));
            ir.removeFromTop (6);
            irName.setBounds (ir.removeFromTop (44));
            clearIrButton.setBounds (ir.removeFromTop (26).removeFromLeft (90));
            auto sim = b;
            cabTypeSelect.setBounds (sim.removeFromTop (24));
            sim.removeFromTop (4);
            micSelect.setBounds (sim.removeFromTop (24));
            sim.removeFromTop (2);
            micPosition.setBounds (sim.removeFromLeft (sim.getWidth() / 2));
            micDistance.setBounds (sim);
        }

        r.removeFromTop (8);
        pedalboardView.setBounds (r.removeFromTop (juce::jmax (370, r.getHeight() - 170)));
        r.removeFromTop (10);
        browser.setBounds (r);

        banner.setBounds (getWidth() / 2 - 420, 6, 840, 34);
        if (midiOverlay != nullptr)
            midiOverlay->setBounds (getLocalBounds());
    }

    // ~30 times a second, from the editor's timer
    void tick()
    {
        if (processor.getStructureChanges() != seenStructure)
        {
            seenStructure = processor.getStructureChanges();
            pedalboardView.rebuild();
        }
        if (processor.getUiChanges() != seenUi)
        {
            seenUi = processor.getUiChanges();
            refreshAll (false);
        }
        updateAmpControls();

        // tempo
        const bool fromDaw = processor.isHostTempoActive();
        if (! bpmLabel.isBeingEdited())
            bpmLabel.setText (juce::String (processor.getBpm(), 1) + " BPM", juce::dontSendNotification);
        bpmLabel.setEditable (! fromDaw, ! fromDaw);
        bpmLabel.setTooltip (fromDaw ? utf8 ("BPM do projeto da DAW") : utf8 ("BPM: clique duas vezes para digitar"));
        tapButton.setEnabled (! fromDaw);
        const double beat = 60.0 / processor.getBpm();
        const bool lit = std::fmod (juce::Time::getMillisecondCounterHiRes() * 0.001, beat) < 0.08;
        tapButton.setColour (juce::TextButton::buttonColourId, lit ? colours::accent : colours::accent.darker (0.5f));

        infoLabel.setText ("Plugin  |  " + juce::String (chain.getSampleRate() / 1000.0, 1) + " kHz"
                               + (fromDaw ? juce::String ("  |  BPM da DAW") : juce::String()),
                           juce::dontSendNotification);

        // MIDI: activity light, learn banner, messages from the processor
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const bool midiLit = now - processor.lastMidiTime() < 0.12;
        midiButton.setColour (juce::TextButton::buttonColourId, midiLit ? colours::accent : colours::panelEdge);
        midiButton.setColour (juce::TextButton::textColourOffId, midiLit ? juce::Colours::black : colours::text);
        int serial = 0;
        const auto text = processor.getBanner (serial);
        if (serial != bannerSerial)
        {
            bannerSerial = serial;
            showBanner (text, 2.0);
            if (midiOverlay != nullptr)
                midiOverlay->panel.rebuild();
        }
        if (processor.getMidiMap().isLearning())
        {
            banner.setText (utf8 ("Aprender MIDI: mexa no controle do seu controlador para \"")
                                + juce::String::fromUTF8 (processor.getMidiMap().learningLabel().c_str()) + utf8 ("\"   (Esc cancela)"),
                            juce::dontSendNotification);
            banner.setVisible (true);
            banner.toFront (false);
        }
        else if (banner.isVisible() && now > bannerUntil)
            banner.setVisible (false);

        // tuner (it can also be switched by MIDI)
        if (tuner.isActive() != processor.isTunerOn())
            tuner.setActive (processor.isTunerOn());
        if (tuner.isActive() && --tunerCountdown <= 0)
        {
            tunerCountdown = 3;
            chain.getTunerTap().latest (tunerBuffer.data(), (int) tunerBuffer.size());
            tuner.setResult (pitchDetector.detect (tunerBuffer.data(), (int) tunerBuffer.size(), chain.getSampleRate()));
        }

        const auto levels = chain.readAndResetLevels();
        inputMeter.setPeak (levels.inputPeak);
        outputMeter.setPeak (levels.outputPeak);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey && processor.getMidiMap().isLearning())
        {
            processor.getMidiMap().cancelLearning();
            showBanner ("Aprender MIDI cancelado.", 1.5);
            return true;
        }
        if ((key.getTextCharacter() == 't' || key.getTextCharacter() == 'T') && ! processor.isHostTempoActive())
        {
            processor.tap();
            return true;
        }
        return false;
    }

private:
    // ---- parameter attachments
    void attach (Knob& k, const char* id)
    {
        if (auto* p = processor.getBridge().find (id))
            sliderAttachments.push_back (std::make_unique<juce::SliderParameterAttachment> (*p, k.slider));
    }
    void attach (juce::ComboBox& box, const char* id)
    {
        if (auto* p = processor.getBridge().find (id))
            boxAttachments.push_back (std::make_unique<juce::ComboBoxParameterAttachment> (*p, box));
    }
    void attach (juce::Button& b, const char* id)
    {
        if (auto* p = processor.getBridge().find (id))
            buttonAttachments.push_back (std::make_unique<juce::ButtonParameterAttachment> (*p, b));
    }
    bool paramOn (const char* id) const
    {
        auto* p = processor.getBridge().find (id);
        return p != nullptr && p->getValue() >= 0.5f;
    }
    int paramIndex (const char* id) const
    {
        auto* p = processor.getBridge().find (id);
        return p != nullptr ? (int) std::lround (p->convertFrom0to1 (p->getValue())) : 0;
    }

    // ---- refresh
    void refreshAll (bool force)
    {
        if (force)
        {
            seenStructure = processor.getStructureChanges();
            seenUi = processor.getUiChanges();
            pedalboardView.rebuild();
        }
        pedalboardView.refreshPedals();

        const auto name = chain.getCaptureName();
        captureName.setText (name.isEmpty() ? juce::String ("Nenhuma captura carregada") : name, juce::dontSendNotification);
        captureInfo.setText (chain.getCaptureDescription(), juce::dontSendNotification);
        if (processor.getCaptureFile().existsAsFile())
            browser.highlight (processor.getCaptureFile());
        irName.setText (chain.hasImpulseResponse() ? chain.getImpulseResponseName() : juce::String ("Sem IR"), juce::dontSendNotification);

        presetSelect.clear (juce::dontSendNotification);
        const auto names = processor.presetNames();
        for (int i = 0; i < names.size(); ++i)
            presetSelect.addItem (names[i], i + 1);
        const int index = names.indexOf (processor.getCurrentPreset());
        if (index >= 0)
            presetSelect.setSelectedId (index + 1, juce::dontSendNotification);
        deletePresetButton.setEnabled (index >= 0);
        if (midiOverlay != nullptr)
            midiOverlay->panel.rebuild();
        lastAmpKey.clear(); // the amp panel texts may have changed
    }

    void updateAmpControls()
    {
        const bool model = paramIndex ("ampSource") == SignalChain::sourceAmpModel;
        const int voicing = juce::jlimit (0, amp::numVoicings() - 1, paramIndex ("ampModel"));
        const bool irMode = paramIndex ("cabMode") == SignalChain::cabinetImpulseResponse;
        const int cabinet = juce::jlimit (0, amp::numCabinets() - 1, paramIndex ("cabType"));
        const auto key = juce::String (model ? 1 : 0) + "|" + juce::String (voicing) + "|" + juce::String (irMode ? 1 : 0) + "|"
                         + juce::String (cabinet) + "|" + chain.getCaptureName() + "|" + chain.getImpulseResponseName() + "|"
                         + juce::String (chain.getCaptureConditioningInputs()) + "|" + juce::String (chain.hasImpulseResponse() ? 1 : 0);
        if (key == lastAmpKey)
            return;
        lastAmpKey = key;

        for (juce::Component* c : std::initializer_list<juce::Component*> { &ampGain, &ampVolume, &ampBass,
                                                                            &ampMiddle, &ampTreble, &ampPresence, &ampMaster })
            c->setVisible (model);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &loadCaptureButton, &prevCapture, &nextCapture, &captureName,
                                                                            &captureInfo, &normalise })
            c->setVisible (! model);
        aidaKnob1.setVisible (! model && chain.getCaptureConditioningInputs() >= 1);
        aidaKnob2.setVisible (! model && chain.getCaptureConditioningInputs() >= 2);
        voicingInfo.setText (model ? utf8 (amp::voicing (voicing).description) : utf8 ("Captura NAM / AIDA-X"), juce::dontSendNotification);
        capturePanel.setHeadline (model ? utf8 (amp::voicing (voicing).name)
                                        : (chain.getCaptureName().isEmpty() ? juce::String ("CAPTURA") : chain.getCaptureName()));
        voicingSelect.setVisible (model);

        for (juce::Component* c : std::initializer_list<juce::Component*> { &loadIrButton, &irName, &clearIrButton })
            c->setVisible (irMode);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &cabTypeSelect, &micSelect, &micPosition, &micDistance })
            c->setVisible (! irMode);
        if (irMode && ! chain.hasImpulseResponse())
            irName.setText (utf8 ("Sem IR: carregue um arquivo (até lá o gabinete simulado é usado)"), juce::dontSendNotification);
        else
            irName.setText (chain.hasImpulseResponse() ? chain.getImpulseResponseName() : juce::String ("Sem IR"), juce::dontSendNotification);

        // the AMP tile on the pedalboard
        juce::String text = model ? utf8 (amp::voicing (voicing).name) : chain.getCaptureName();
        if (irMode && chain.hasImpulseResponse())
            text << "\n" << chain.getImpulseResponseName();
        else
            text << "\n" << utf8 (amp::cabinet (cabinet).name);
        pedalboardView.setCaptureName (text);
    }

    // ---- files
    void loadCapture (const juce::File& file)
    {
        juce::String error;
        if (! processor.loadCapture (file, error))
            showError ("Captura", error);
    }

    void chooseCapture()
    {
        const auto current = processor.getCaptureFile();
        const auto start = current.existsAsFile() ? current.getParentDirectory() : browser.getLibraryFolder();
        chooser = std::make_unique<juce::FileChooser> ("Escolha uma captura NAM ou AIDA-X", start, "*.nam;*.json;*.aidax");
        juce::Component::SafePointer<Content> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe != nullptr && fc.getResult().existsAsFile())
                                      safe->loadCapture (fc.getResult());
                              });
    }

    void chooseImpulseResponse()
    {
        const auto current = processor.getImpulseResponseFile();
        chooser = std::make_unique<juce::FileChooser> ("Escolha um IR de gabinete",
                                                       current.existsAsFile() ? current.getParentDirectory() : juce::File(),
                                                       "*.wav;*.aif;*.aiff");
        juce::Component::SafePointer<Content> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr || ! fc.getResult().existsAsFile())
                                      return;
                                  juce::String error;
                                  if (! safe->processor.loadImpulseResponse (fc.getResult(), error))
                                      safe->showError ("IR", error);
                              });
    }

    void chooseLibraryFolder()
    {
        chooser = std::make_unique<juce::FileChooser> ("Pasta da biblioteca de capturas", browser.getLibraryFolder());
        juce::Component::SafePointer<Content> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr || ! fc.getResult().isDirectory())
                                      return;
                                  safe->browser.setLibraryFolder (fc.getResult());
                                  safe->processor.setLibraryFolder (fc.getResult());
                              });
    }

    void showError (const juce::String& title, const juce::String& message)
    {
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon)
                                          .withTitle (title).withMessage (message).withButton ("OK", 1).withAssociatedComponent (this),
                                      nullptr);
    }

    // ---- presets
    void savePresetAs()
    {
        auto* w = new juce::AlertWindow (utf8 ("Salvar pedaleira"), utf8 ("Nome da pedaleira (amp, gabinete, pedais, ordem e BPM):"),
                                         juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", presetSelect.getSelectedId() > 0 ? presetSelect.getText() : juce::String());
        w->addButton ("Salvar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int result)
        {
            if (safe == nullptr || result != 1)
                return;
            juce::String error;
            if (! safe->processor.savePreset (w->getTextEditorContents ("name"), error))
                safe->showError ("Pedaleira", error);
        }), true);
    }

    void deleteCurrentPreset()
    {
        if (presetSelect.getSelectedId() <= 0)
            return;
        const auto name = presetSelect.getText();
        const auto options = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
                                 .withTitle (utf8 ("Excluir pedaleira")).withMessage (utf8 ("Excluir \"") + name + "\"?")
                                 .withButton ("Excluir", 1).withButton ("Cancelar", 0).withAssociatedComponent (this);
        juce::Component::SafePointer<Content> safe (this);
        juce::AlertWindow::showAsync (options, [safe, name] (int ok)
        {
            if (safe != nullptr && ok == 1)
                safe->processor.deletePreset (name);
        });
    }

    // ---- MIDI
    void startMidiLearn (const juce::String& target, midi::Kind kind, const juce::String& label)
    {
        processor.startMidiLearn (target, kind, label);
        banner.toFront (false);
        grabKeyboardFocus(); // Esc cancels
    }

    void showBanner (const juce::String& text, double seconds)
    {
        banner.setText (text, juce::dontSendNotification);
        banner.setVisible (true);
        banner.toFront (false);
        bannerUntil = juce::Time::getMillisecondCounterHiRes() * 0.001 + seconds;
    }

    void showMidiPanel()
    {
        midiOverlay = std::make_unique<MidiOverlay> (processor.getMidiMap(), processor.presetNames());
        auto& panel = midiOverlay->panel;
        panel.onLearn = [this] (const juce::String& t, midi::Kind k, const juce::String& l) { startMidiLearn (t, k, l); };
        panel.onChanged = [this] { processor.midiMapChanged(); };
        panel.rebuild();
        midiOverlay->onClose = [this] { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<Content> (this)]
                                                                         { if (safe != nullptr) safe->midiOverlay.reset(); }); };
        addAndMakeVisible (*midiOverlay);
        midiOverlay->setBounds (getLocalBounds());
        banner.toFront (false);
    }

    PluginProcessor& processor;
    SignalChain& chain;
    StudioLookAndFeel lookAndFeel;
    real::ChickenHeadLook chickenLook;
    real::PedalKnobLook pedalKnobLook;

    // header
    juce::Label appTitle, infoLabel, bpmLabel;
    juce::ComboBox presetSelect;
    juce::TextButton savePresetButton { "Salvar" }, deletePresetButton { "Excluir" };
    juce::TextButton tapButton { "TAP" }, midiButton { "MIDI" };
    juce::ToggleButton hostTempo { "BPM da DAW" };
    TunerDisplay tuner;
    PitchDetector pitchDetector;
    std::vector<float> tunerBuffer;
    int tunerCountdown = 0;

    // rack
    ModulePanel inputPanel { "ENTRADA", false }, gatePanel { "NOISE GATE" }, capturePanel { "AMP" },
                cabPanel { "GABINETE" }, eqPanel { "EQUALIZADOR", false }, outputPanel { utf8 ("SAÍDA"), false };
    Knob inputGain { "GANHO", -24.0, 24.0, 0.0, " dB" };
    Meter inputMeter;
    Knob gateThreshold { "LIMIAR", -90.0, -20.0, -60.0, " dB" };

    juce::TextButton loadCaptureButton { "Carregar captura..." }, prevCapture { "<" }, nextCapture { ">" };
    juce::Label captureName, captureInfo;
    juce::ToggleButton normalise { "Normalizar volume" };
    Knob aidaKnob1 { "PARAM 1", 0.0, 1.0, 0.5, "" }, aidaKnob2 { "PARAM 2", 0.0, 1.0, 0.5, "" };
    juce::ComboBox ampSourceSelect, voicingSelect;
    juce::Label voicingInfo;
    Knob ampGain { "GAIN", 0.0, 10.0, 5.0, "" }, ampVolume { "VOLUME", 0.0, 10.0, 5.0, "" },
         ampBass { "BASS", 0.0, 10.0, 5.0, "" }, ampMiddle { "MIDDLE", 0.0, 10.0, 5.0, "" },
         ampTreble { "TREBLE", 0.0, 10.0, 5.0, "" }, ampPresence { "PRESENCE", 0.0, 10.0, 5.0, "" },
         ampMaster { "MASTER", 0.0, 10.0, 5.0, "" };

    juce::TextButton loadIrButton { "Carregar IR..." }, clearIrButton { "Remover" };
    juce::Label irName;
    juce::ComboBox cabModeSelect, cabTypeSelect, micSelect;
    Knob micPosition { utf8 ("POSIÇÃO"), 0.0, 100.0, 30.0, " %" }, micDistance { utf8 ("DISTÂNCIA"), 0.0, 100.0, 10.0, " %" };

    Knob bass { "GRAVES", -12.0, 12.0, 0.0, " dB" }, middle { utf8 ("MÉDIOS"), -12.0, 12.0, 0.0, " dB" },
         treble { "AGUDOS", -12.0, 12.0, 0.0, " dB" };
    Knob outputGain { "VOLUME", -40.0, 12.0, 0.0, " dB" };
    Meter outputMeter;

    // the MIDI learn listener must exist before the pedal pop-ups look for it
    MidiLearnMouse midiMouse;
    PedalboardView pedalboardView { chain.getPedalboard() };
    CaptureBrowser browser;

    juce::Label banner;
    double bannerUntil = 0.0;
    int bannerSerial = 0;
    std::unique_ptr<MidiOverlay> midiOverlay;
    std::unique_ptr<juce::FileChooser> chooser;

    std::vector<std::unique_ptr<juce::SliderParameterAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<juce::ComboBoxParameterAttachment>> boxAttachments;
    std::vector<std::unique_ptr<juce::ButtonParameterAttachment>> buttonAttachments;

    int seenStructure = -1, seenUi = -1;
    juce::String lastAmpKey;
};

// ============================================================================ PluginEditor
PluginEditor::PluginEditor (PluginProcessor& p) : AudioProcessorEditor (p), processor (p)
{
    content = std::make_unique<Content> (p);
    content->setSize (designWidth, designHeight);
    addAndMakeVisible (*content);

    setResizable (true, true);
    if (auto* c = getConstrainer())
    {
        c->setFixedAspectRatio ((double) designWidth / designHeight);
        c->setSizeLimits (designWidth / 2, designHeight / 2, designWidth * 3 / 2, designHeight * 3 / 2);
    }
    const float scale = juce::jlimit (0.5f, 1.5f, processor.getEditorScale());
    setSize (juce::roundToInt (designWidth * scale), juce::roundToInt (designHeight * scale));
    setWantsKeyboardFocus (true);
    startTimerHz (30);
}

PluginEditor::~PluginEditor()
{
    stopTimer();
    processor.setEditorScale ((float) getWidth() / (float) designWidth);
    processor.setTunerOn (false); // no muted plugin without its window
    content.reset();
}

void PluginEditor::paint (juce::Graphics& g) { g.fillAll (colours::background); }

void PluginEditor::resized()
{
    const float scale = (float) getWidth() / (float) designWidth;
    content->setTransform (juce::AffineTransform::scale (scale));
}

bool PluginEditor::keyPressed (const juce::KeyPress& key) { return content->keyPressed (key); }

void PluginEditor::timerCallback() { content->tick(); }

} // namespace gsp::plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new gsp::plugin::PluginProcessor(); }
