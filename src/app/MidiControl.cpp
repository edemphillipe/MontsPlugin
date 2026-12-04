#include "MidiControl.h"

namespace gsp::ui
{

namespace
{
// Every live instance (the plugin can have several windows open); `instance` is the one in
// use: the newest, or the one the mouse was last over.
MidiLearnMouse* instance = nullptr;
juce::Array<MidiLearnMouse*>& allInstances()
{
    static juce::Array<MidiLearnMouse*> list;
    return list;
}

juce::String kindName (midi::Kind k)
{
    return k == midi::Kind::continuous ? "continuous" : k == midi::Kind::toggle ? "toggle" : "press";
}
midi::Kind kindFrom (const juce::String& s)
{
    return s == "toggle" ? midi::Kind::toggle : s == "press" ? midi::Kind::press : midi::Kind::continuous;
}
} // namespace

void tagMidi (juce::Component& c, const juce::String& target, midi::Kind kind, const juce::String& label)
{
    auto& p = c.getProperties();
    p.set ("midiTarget", target);
    p.set ("midiKind", kindName (kind));
    p.set ("midiLabel", label);
}

MidiLearnMouse::MidiLearnMouse()
{
    allInstances().add (this);
    instance = this;
}
MidiLearnMouse::~MidiLearnMouse()
{
    allInstances().removeFirstMatchingValue (this);
    if (instance == this)
        instance = allInstances().getLast();
}
MidiLearnMouse* MidiLearnMouse::get() { return instance; }
void MidiLearnMouse::mouseEnter (const juce::MouseEvent&) { instance = this; }

void MidiLearnMouse::mouseDown (const juce::MouseEvent& e)
{
    if (! isMidiMenuClick (e))
        return;
    juce::Component* c = e.eventComponent;
    while (c != nullptr && ! c->getProperties().contains ("midiTarget"))
        c = c->getParentComponent();
    if (c == nullptr)
        return;
    const auto target = c->getProperties()["midiTarget"].toString();
    const auto kind = kindFrom (c->getProperties()["midiKind"].toString());
    const auto label = c->getProperties()["midiLabel"].toString();
    const auto current = describe ? describe (target) : juce::String();

    juce::PopupMenu m;
    m.addSectionHeader ("MIDI: " + label);
    m.addItem (1, current.isEmpty() ? juce::String ("Aprender MIDI...") : juce::String::fromUTF8 ("Aprender MIDI de novo... (agora: ") + current + ")");
    if (current.isNotEmpty())
        m.addItem (2, "Remover o MIDI deste controle");
    juce::Component::SafePointer<juce::Component> safe (c);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (c), [this, target, kind, label] (int r)
    {
        if (r == 1 && onLearn) onLearn (target, kind, label);
        if (r == 2 && onForget) onForget (target);
    });
}

const std::vector<MidiCommand>& midiCommands()
{
    static const std::vector<MidiCommand> cmds {
        { "cmd:tap", "TAP tempo", midi::Kind::press },
        { "cmd:tuner", "Afinador liga / desliga", midi::Kind::press },
        { "cmd:presetNext", "Próxima pedaleira", midi::Kind::press },
        { "cmd:presetPrev", "Pedaleira anterior", midi::Kind::press },
        { "cmd:play", "Tocar / parar (gravação)", midi::Kind::press },
        { "cmd:record", "Gravar", midi::Kind::press },
    };
    return cmds;
}

// ============================================================================ MidiPanel
MidiPanel::MidiPanel (midi::MidiMap& m, juce::StringArray presetNames, bool daw)
    : map (m), presets (std::move (presetNames)), insideDaw (daw)
{
    auto heading = [this] (juce::Label& l, const juce::String& text)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        l.setColour (juce::Label::textColourId, colours::accent);
        addAndMakeVisible (l);
    };
    heading (title, "CONTROLE MIDI");
    heading (inputsTitle, "Entradas MIDI");
    heading (cmdTitle, "Comandos");
    heading (mapTitle, "Controles mapeados");
    title.setFont (juce::FontOptions (16.0f, juce::Font::bold));

    hint.setText (juce::String::fromUTF8 ("Para mapear um knob, pedal (liga/desliga) ou LED de módulo: clique nele com o botão direito, "
                                          "escolha \"Aprender MIDI\" e mexa no controle do seu controlador."), juce::dontSendNotification);
    hint.setFont (juce::FontOptions (12.5f));
    hint.setMinimumHorizontalScale (1.0f); // wrap instead of squeezing
    hint.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (hint);

    channel.addItem ("Todos os canais", 1);
    for (int c = 1; c <= 16; ++c)
        channel.addItem ("Canal " + juce::String (c), c + 1);
    channel.setSelectedId (map.channelFilter + 1, juce::dontSendNotification);
    channel.onChange = [this] { map.channelFilter = channel.getSelectedId() - 1; if (onChanged) onChanged(); };
    addAndMakeVisible (channel);

    programChange.setToggleState (map.programChangeOn, juce::dontSendNotification);
    programChange.onClick = [this] { map.programChangeOn = programChange.getToggleState(); if (onChanged) onChanged(); };
    addAndMakeVisible (programChange);
    juce::String pc = juce::String::fromUTF8 ("Program Change 1 carrega a 1ª pedaleira da lista (ordem alfabética), 2 a 2ª...");
    for (int i = 0; i < juce::jmin (4, presets.size()); ++i)
        pc << (i == 0 ? "  " : ", ") << "PC " << (i + 1) << " = " << presets[i];
    if (presets.size() > 4) pc << "...";
    pcInfo.setText (pc, juce::dontSendNotification);
    pcInfo.setFont (juce::FontOptions (12.0f));
    pcInfo.setMinimumHorizontalScale (1.0f);
    pcInfo.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (pcInfo);

    for (const auto& c : midiCommands())
    {
        if (insideDaw && (juce::String (c.target) == "cmd:play" || juce::String (c.target) == "cmd:record"))
            continue; // no recording tab in the plugin
        auto* l = cmdLabels.add (new juce::Label ({}, juce::String::fromUTF8 (c.name)));
        l->setFont (juce::FontOptions (12.5f));
        addAndMakeVisible (l);
        auto* b = cmdButtons.add (new juce::TextButton ("Aprender"));
        const juce::String target (c.target), name = juce::String::fromUTF8 (c.name);
        const auto kind = c.kind;
        b->onClick = [this, target, kind, name] { if (onLearn) onLearn (target, kind, name); };
        addAndMakeVisible (b);
    }

    viewport.setViewedComponent (&list, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    setSize (620, 600);
}

void MidiPanel::rebuild()
{
    inputToggles.clear();
    if (listInputs)
        for (const auto& [name, on] : listInputs())
        {
            auto* t = inputToggles.add (new juce::ToggleButton (name));
            t->setToggleState (on, juce::dontSendNotification);
            t->onClick = [this, t, n = name] { if (setInputEnabled) setInputEnabled (n, t->getToggleState()); };
            addAndMakeVisible (t);
        }
    if (inputToggles.isEmpty())
    {
        auto* t = inputToggles.add (new juce::ToggleButton (insideDaw
            ? juce::String::fromUTF8 ("O MIDI vem da DAW: envie o controlador para a trilha deste plugin")
            : juce::String::fromUTF8 ("Nenhum controlador MIDI conectado (conecte e abra esta janela de novo)")));
        t->setEnabled (false);
        addAndMakeVisible (t);
    }

    for (int i = 0, button = 0; i < (int) midiCommands().size(); ++i)
    {
        const juce::String target (midiCommands()[(size_t) i].target);
        if (insideDaw && (target == "cmd:play" || target == "cmd:record"))
            continue;
        const auto* b = map.bindingFor (target.toStdString());
        cmdButtons[button++]->setButtonText (b != nullptr ? b->sourceText() : juce::String ("Aprender"));
    }

    ownedRowParts.clear();
    rows.clear();
    int y = 0;
    for (const auto& b : map.getBindings())
    {
        auto* row = rows.add (new juce::Component());
        auto* l = new juce::Label ({}, juce::String::fromUTF8 (b.label.c_str()));
        l->setFont (juce::FontOptions (12.5f));
        auto* s = new juce::Label ({}, b.sourceText() + (b.kind != midi::Kind::continuous && b.source == midi::Binding::Source::cc
                                                          ? (b.momentary ? juce::String::fromUTF8 (" · momentâneo") : juce::String::fromUTF8 (" · liga/desliga")) : juce::String()));
        s->setFont (juce::FontOptions (12.0f));
        s->setColour (juce::Label::textColourId, colours::textDim);
        auto* x = new juce::TextButton ("Remover");
        const auto target = b.target;
        x->onClick = [this, target] { juce::MessageManager::callAsync ([this, target] { map.remove (target); if (onChanged) onChanged(); rebuild(); }); };
        row->addAndMakeVisible (l);
        row->addAndMakeVisible (s);
        row->addAndMakeVisible (x);
        l->setBounds (0, 2, 250, 22);
        s->setBounds (250, 2, 220, 22);
        x->setBounds (480, 2, 80, 22);
        ownedRowParts.add (l); ownedRowParts.add (s); ownedRowParts.add (x);
        row->setBounds (0, y, 570, 26);
        list.addAndMakeVisible (row);
        y += 28;
    }
    if (map.getBindings().empty())
    {
        auto* row = rows.add (new juce::Component());
        auto* l = new juce::Label ({}, "Nenhum controle mapeado ainda.");
        l->setColour (juce::Label::textColourId, colours::textDim);
        row->addAndMakeVisible (l);
        ownedRowParts.add (l);
        l->setBounds (0, 2, 400, 22);
        row->setBounds (0, 0, 570, 26);
        list.addAndMakeVisible (row);
        y = 28;
    }
    list.setSize (570, y);
    resized();
}

void MidiPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
}

void MidiPanel::resized()
{
    auto r = getLocalBounds().reduced (16, 12);
    title.setBounds (r.removeFromTop (26));
    hint.setBounds (r.removeFromTop (38));
    r.removeFromTop (6);
    inputsTitle.setBounds (r.removeFromTop (20));
    for (auto* t : inputToggles)
        t->setBounds (r.removeFromTop (24));
    r.removeFromTop (6);
    auto row = r.removeFromTop (26);
    channel.setBounds (row.removeFromLeft (170));
    row.removeFromLeft (12);
    programChange.setBounds (row);
    pcInfo.setBounds (r.removeFromTop (38));
    r.removeFromTop (6);
    cmdTitle.setBounds (r.removeFromTop (20));
    for (int i = 0; i < cmdLabels.size(); ++i)
    {
        auto line = r.removeFromTop (26);
        auto left = line.removeFromLeft (line.getWidth() / 2);
        cmdLabels[i]->setBounds (left.removeFromLeft (180));
        cmdButtons[i]->setBounds (left.reduced (0, 1).withWidth (juce::jmin (left.getWidth(), 120)));
        juce::ignoreUnused (line);
    }
    r.removeFromTop (8);
    mapTitle.setBounds (r.removeFromTop (20));
    viewport.setBounds (r);
}

} // namespace gsp::ui
