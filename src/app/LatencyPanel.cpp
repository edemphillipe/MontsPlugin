#include "LatencyPanel.h"

namespace gsp::ui
{

namespace
{
juce::String u (const char* s) { return juce::String::fromUTF8 (s); }
juce::String ms (double v) { return juce::String (v, 1) + " ms"; }
}

LatencyPanel::LatencyPanel()
{
    auto heading = [this] (juce::Label& l, const juce::String& t, float size = 13.0f)
    {
        l.setText (t, juce::dontSendNotification);
        l.setFont (juce::FontOptions (size, juce::Font::bold));
        l.setColour (juce::Label::textColourId, colours::accent);
        addAndMakeVisible (l);
    };
    heading (title, u ("LATÊNCIA"), 16.0f);
    heading (monitorTitle, u ("O que você ouve enquanto toca"));
    heading (recTitle, u ("Alinhamento das gravações"));
    for (auto* l : { &monitorText, &recText, &cableText, &status, &fineLabel })
    {
        l->setFont (juce::FontOptions (12.5f));
        l->setMinimumHorizontalScale (1.0f);
        l->setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (l);
    }
    cableText.setColour (juce::Label::textColourId, colours::textDim);
    cableText.setText (u ("Para medir: ligue um cabo da SAÍDA da interface (ou da saída de fone) na ENTRADA onde está a guitarra, "
                          "abaixe o volume dos fones (vão tocar 8 cliques) e clique em Medir. Leva 3 segundos. "
                          "A medição fica salva para esta interface, taxa e buffer."), juce::dontSendNotification);
    fineLabel.setText (u ("Ajuste fino (se ainda sentir a gravação adiantada ou atrasada):"), juce::dontSendNotification);

    audioButton.onClick = [this] { if (onOpenAudioSettings) onOpenAudioSettings(); };
    measureButton.onClick = [this] { if (onMeasure) onMeasure(); };
    driverButton.onClick = [this] { if (onUseDriver) onUseDriver(); };
    measureButton.setColour (juce::TextButton::buttonColourId, colours::accent.darker (0.2f));
    measureButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    for (auto* b : { &audioButton, &measureButton, &driverButton })
        addAndMakeVisible (b);

    fine.setSliderStyle (juce::Slider::LinearHorizontal);
    fine.setTextBoxStyle (juce::Slider::TextBoxRight, false, 80, 20);
    fine.setRange (-30.0, 30.0, 0.1);
    fine.setTextValueSuffix (" ms");
    fine.setDoubleClickReturnValue (true, 0.0);
    fine.setTooltip (u ("Positivo: a gravação vai mais para trás (use se ela estiver atrasada). Negativo: vai mais para frente. Duplo clique zera."));
    fine.onValueChange = [this] { if (onFineChanged) onFineChanged (fine.getValue()); };
    addAndMakeVisible (fine);
    setSize (600, 470);
}

void LatencyPanel::setInfo (const Info& i)
{
    if (i.rate <= 0.0)
    {
        monitorText.setText (u ("Nenhuma interface de áudio aberta."), juce::dontSendNotification);
        recText.setText ({}, juce::dontSendNotification);
        measureButton.setEnabled (false);
        return;
    }
    measureButton.setEnabled (true);
    const double bufferMs = 1000.0 * i.buffer / i.rate;
    const double monitorMs = 1000.0 * (i.reported + i.buffer) / i.rate;
    juce::String m;
    m << i.deviceType << " · " << i.deviceName << " · " << juce::String (i.rate / 1000.0, 1) << " kHz · buffer " << i.buffer
      << " (" << ms (bufferMs) << ")\n"
      << u ("Atraso estimado entre tocar e ouvir: ~") << ms (monitorMs) << ".  ";
    if (monitorMs <= 10.0)
        m << u ("Ótimo: abaixo de 10 ms quase ninguém percebe.");
    else
    {
        m << u ("Para diminuir: ");
       #if JUCE_WINDOWS
        if (! i.deviceType.containsIgnoreCase ("ASIO"))
            m << u ("use o driver ASIO da sua interface (não o Windows Audio) e ");
       #endif
        m << u ("escolha buffer 64 ou 128 em Configurar áudio. Se o som falhar (estalos), volte um passo.");
    }
    monitorText.setText (m, juce::dontSendNotification);

    juce::String r;
    if (i.measured >= 0)
        r << u ("Medido com cabo: ") << ms (1000.0 * i.measured / i.rate) << " (" << i.measured << " amostras). ";
    else
        r << u ("Ainda não medido. Usando o valor que o driver informa: ") << ms (1000.0 * i.reported / i.rate)
          << u (", que muitas vezes não é exato (é por isso que a gravação pode ficar fora do tempo). ");
    if (std::abs (i.fineMs) >= 0.05)
        r << u ("Com o ajuste fino: ") << ms (1000.0 * i.used / i.rate) << ".";
    recText.setText (r, juce::dontSendNotification);
    driverButton.setEnabled (i.measured >= 0);
    fine.setValue (i.fineMs, juce::dontSendNotification);
}

void LatencyPanel::setStatus (const juce::String& text, bool error)
{
    status.setText (text, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, error ? juce::Colour (0xffff7060) : juce::Colour (0xff7ee08a));
}

void LatencyPanel::setMeasuring (bool on)
{
    measureButton.setEnabled (! on);
    measureButton.setButtonText (on ? u ("Medindo...") : u ("Medir com cabo"));
}

void LatencyPanel::paint (juce::Graphics& g) { g.fillAll (colours::background); }

void LatencyPanel::resized()
{
    auto r = getLocalBounds().reduced (16, 12);
    title.setBounds (r.removeFromTop (26));
    monitorTitle.setBounds (r.removeFromTop (20));
    monitorText.setBounds (r.removeFromTop (68));
    audioButton.setBounds (r.removeFromTop (26).withWidth (170));
    r.removeFromTop (12);
    recTitle.setBounds (r.removeFromTop (20));
    recText.setBounds (r.removeFromTop (52));
    cableText.setBounds (r.removeFromTop (54));
    auto row = r.removeFromTop (28);
    measureButton.setBounds (row.removeFromLeft (150));
    row.removeFromLeft (10);
    driverButton.setBounds (row.removeFromLeft (180));
    r.removeFromTop (4);
    status.setBounds (r.removeFromTop (40));
    fineLabel.setBounds (r.removeFromTop (20));
    fine.setBounds (r.removeFromTop (26));
}

} // namespace gsp::ui
