#include "StudioView.h"

#include "studio/Transpose.h"

namespace gsp::ui
{
using studio::StudioEngine;

// renders the reference music in another key on a background thread
struct StudioView::TransposeJob final : juce::Thread
{
    TransposeJob (juce::File source, juce::File target, int st)
        : juce::Thread ("Guitar Studio Pro transpose"), in (std::move (source)), out (std::move (target)), semitones (st)
    {
        formats.registerBasicFormats();
        startThread();
    }
    ~TransposeJob() override { stopThread (10000); }
    void run() override
    {
        ok = studio::renderTransposed (in, out, semitones, formats, error, [this] (double p)
        {
            progress = p;
            return ! threadShouldExit();
        });
        done = true;
    }
    const juce::File in, out;
    const int semitones;
    juce::AudioFormatManager formats;
    std::atomic<double> progress { 0.0 };
    std::atomic<bool> done { false };
    bool ok = false;
    juce::String error;
};

namespace
{
const juce::Colour recordRed { 0xffe0433a };
const juce::Colour laneBg { 0xff1b1d22 };
const juce::Colour clipColour { 0xff3c4a5c };
const juce::Colour waveColour { 0xffc9d6e6 };

juce::String formatTime (double seconds)
{
    seconds = juce::jmax (0.0, seconds);
    const int m = (int) (seconds / 60.0);
    const double s = seconds - m * 60.0;
    return juce::String (m) + ":" + juce::String (s, 1).paddedLeft ('0', 4);
}

void setupSmallSlider (juce::Slider& s, double min, double max, double def, const juce::String& suffix)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    s.setRange (min, max, 0.1);
    s.setValue (def, juce::dontSendNotification);
    s.setDoubleClickReturnValue (true, def);
    s.setTextValueSuffix (suffix);
    s.setPopupDisplayEnabled (true, true, nullptr);
    s.setColour (juce::Slider::trackColourId, colours::accent.withAlpha (0.7f));
    s.setColour (juce::Slider::backgroundColourId, colours::ledOff);
    s.setColour (juce::Slider::thumbColourId, colours::text);
}

void setupToggle (juce::TextButton& b, juce::Colour on)
{
    b.setClickingTogglesState (true);
    b.setColour (juce::TextButton::buttonOnColourId, on);
    b.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
}
} // namespace

namespace
{
// type straight into the name field of a dialog (the old name is selected)
void focusText (juce::AlertWindow& w)
{
    if (auto* ed = w.getTextEditor ("name"))
    {
        ed->grabKeyboardFocus();
        ed->selectAll();
    }
}
} // namespace

// ================================================================ TrackHeader
TrackHeader::TrackHeader()
{
    name.setEditable (false, true);
    name.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    name.setColour (juce::Label::textColourId, colours::text);
    name.setTooltip (utf8 ("Clique duas vezes para renomear"));
    addAndMakeVisible (name);

    setupToggle (arm, recordRed);
    arm.setTooltip (utf8 ("Armar: a próxima gravação substitui esta faixa (a gravação antiga continua salva na pasta)"));
    setupToggle (mute, juce::Colour (0xff5aa0e0));
    mute.setTooltip ("Mudo");
    setupToggle (solo, colours::accent);
    solo.setTooltip ("Solo");
    reamp.setTooltip (utf8 ("Reamp: toca a gravação limpa desta faixa pelo amp e pedais atuais e grava o novo som"));
    remove.setTooltip ("Apagar a faixa do projeto (os arquivos ficam na pasta Takes)");
    takes.setTooltip (utf8 ("Takes desta faixa: voltar para uma gravação anterior ou carregar o timbre usado nela"));
    for (auto* b : { &arm, &mute, &solo, &reamp, &remove, &takes })
        addAndMakeVisible (b);

    setupSmallSlider (volume, -60.0, 6.0, 0.0, " dB");
    volume.setTooltip ("Volume");
    setupSmallSlider (pan, -1.0, 1.0, 0.0, "");
    pan.setRange (-1.0, 1.0, 0.01);
    pan.setTooltip ("Pan: esquerda / direita");
    addAndMakeVisible (volume);
    addAndMakeVisible (pan);
}

void TrackHeader::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (selected ? recordRed : colours::panelEdge);
    g.drawRoundedRectangle (r, 5.0f, selected ? 1.6f : 1.0f);
    g.setColour (colours::textDim);
    g.setFont (juce::FontOptions (10.0f));
    const auto row2 = getLocalBounds().reduced (6, 3).removeFromBottom (18);
    g.drawText ("VOL", row2.withWidth (24), juce::Justification::centredLeft);
    g.drawText ("PAN", row2.withX (row2.getX() + 156).withWidth (24), juce::Justification::centredLeft);
}

void TrackHeader::resized()
{
    auto r = getLocalBounds().reduced (6, 3);
    auto row1 = r.removeFromTop (22);
    remove.setBounds (row1.removeFromRight (24));
    row1.removeFromRight (4);
    solo.setBounds (row1.removeFromRight (24));
    row1.removeFromRight (2);
    mute.setBounds (row1.removeFromRight (24));
    row1.removeFromRight (2);
    arm.setBounds (row1.removeFromRight (24));
    row1.removeFromRight (4);
    takes.setBounds (row1.removeFromRight (56));
    row1.removeFromRight (4);
    name.setBounds (row1);
    auto row2 = r.removeFromBottom (18);
    row2.removeFromLeft (24);
    volume.setBounds (row2.removeFromLeft (128));
    row2.removeFromLeft (28);
    pan.setBounds (row2.removeFromLeft (52));
    row2.removeFromLeft (4);
    reamp.setBounds (row2);
}

// ================================================================ StudioView
StudioView::StudioView (StudioEngine& e, studio::Project& p, juce::PropertiesFile& s)
    : engine (e), project (p), settings (s)
{
    projectSelect.setTextWhenNothingSelected ("Projeto");
    projectSelect.setTooltip (utf8 ("Projetos de gravação (pasta Documentos/Guitar Studio Pro/Gravações)"));
    projectSelect.onChange = [this]
    {
        if (projectSelect.getSelectedId() > 0)
            openProject (projectsRoot().getChildFile (projectSelect.getText()));
    };
    newProjectButton.onClick = [this] { newProject(); };
    projectMenuButton.onClick = [this] { showProjectMenu(); };
    projectMenuButton.setTooltip (utf8 ("Renomear, apagar ou abrir a pasta do projeto"));

    toStartButton.setTooltip (utf8 ("Voltar ao início"));
    toStartButton.onClick = [this] { project.seek (0); repaint(); };
    playButton.setTooltip (utf8 ("Tocar / pausar (barra de espaço)"));
    playButton.onClick = [this] { togglePlay(); };
    stopButton.onClick = [this] { project.stop(); };
    recordButton.setTooltip (utf8 ("Gravar (tecla R). Grava a guitarra limpa (DI) e o som com amp e pedais"));
    recordButton.onClick = [this] { startRecording(); };
    recordButton.setColour (juce::TextButton::buttonColourId, recordRed.darker (0.6f));
    timeLabel.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    timeLabel.setJustificationType (juce::Justification::centred);
    timeLabel.setColour (juce::Label::textColourId, colours::accent);
    timeLabel.setColour (juce::Label::backgroundColourId, juce::Colours::black.withAlpha (0.4f));

    clickToggle.setTooltip (utf8 ("Metrônomo no BPM do TAP (só você ouve; não vai para a gravação nem para o mix)"));
    clickToggle.onClick = [this]
    {
        project.session().clickOn = clickToggle.getToggleState();
        project.pushMixer();
        project.save();
    };
    setupSmallSlider (clickVolume, -40.0, 0.0, -12.0, " dB");
    clickVolume.setTooltip (utf8 ("Volume do metrônomo"));
    clickVolume.onValueChange = [this] { project.session().clickVolumeDb = (float) clickVolume.getValue(); project.pushMixer(); };
    clickVolume.onDragEnd = [this] { project.save(); };
    exportButton.setTooltip (utf8 ("Junta todas as faixas (com volume, pan, mudo e solo) e a música de referência num WAV estéreo"));
    exportButton.onClick = [this] { exportMix(); };
    masterToggle.setToggleState (settings.getBoolValue ("exportMaster", true), juce::dontSendNotification);
    masterToggle.setTooltip (utf8 ("Masterização automática ao exportar: EQ de limpeza, compressão suave e limitador. "
                                   "Deixa a música no volume das plataformas (−14 LUFS, Spotify/YouTube) com pico abaixo de −1 dBTP."));
    masterToggle.onClick = [this] { settings.setValue ("exportMaster", masterToggle.getToggleState()); };
    addAndMakeVisible (masterToggle);
    latencyButton.setTooltip (utf8 ("Atraso da interface: medir com um cabo para a gravação ficar no tempo certo, e dicas para ouvir com menos atraso"));
    latencyButton.onClick = [this] { if (onLatency) onLatency(); };

    refButton.onClick = [this] { chooseReference(); };
    refButton.setTooltip (utf8 ("Carregar uma música para tocar junto (WAV, AIFF, FLAC, MP3, OGG...)"));
    refRemove.onClick = [this] { project.clearBacking(); };
    setupSmallSlider (refVolume, -40.0, 6.0, -6.0, " dB");
    refVolume.setTooltip (utf8 ("Volume da música de referência"));
    refVolume.onValueChange = [this] { project.session().backingVolumeDb = (float) refVolume.getValue(); project.pushMixer(); };
    refVolume.onDragEnd = [this] { project.save(); };
    refMute.onClick = [this] { project.session().backingMute = refMute.getToggleState(); project.pushMixer(); project.save(); };
    refName.setColour (juce::Label::textColourId, colours::text);
    refName.setColour (juce::Label::backgroundColourId, juce::Colours::black.withAlpha (0.55f));
    refName.setFont (juce::FontOptions (11.0f));
    refName.setInterceptsMouseClicks (false, false);

    noticeLabel.setColour (juce::Label::textColourId, colours::textDim);
    noticeLabel.setFont (juce::FontOptions (12.0f));

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &projectSelect, &newProjectButton, &projectMenuButton, &toStartButton, &playButton, &stopButton, &recordButton,
             &timeLabel, &clickToggle, &clickVolume, &exportButton, &latencyButton, &refButton, &refRemove, &refName, &refVolume, &refMute, &noticeLabel })
        addAndMakeVisible (c);

    for (int st = -12; st <= 12; ++st)
        refKey.addItem (studio::describeSemitones (st), st + 13);
    refKey.setSelectedId (13, juce::dontSendNotification);
    refKey.setTooltip (utf8 ("Tom da música de referência: muda o tom sem mudar o andamento. "
                             "A primeira vez em cada tom leva alguns segundos para preparar."));
    refKey.onChange = [this] { startTranspose (refKey.getSelectedId() - 13); };
    addAndMakeVisible (refKey);

    // edit bar
    splitButton.setTooltip (utf8 ("Corta o trecho na posição do cursor (tecla S). Clique num trecho antes para escolher a faixa."));
    deleteButton.setTooltip (utf8 ("Apaga o trecho selecionado (tecla Delete). O áudio continua na pasta Takes."));
    undoButton.setTooltip (utf8 ("Desfazer a última edição (Ctrl+Z / Cmd+Z)"));
    redoButton.setTooltip (utf8 ("Refazer (Ctrl+Shift+Z / Cmd+Shift+Z)"));
    splitButton.onClick = [this] { splitAtPlayhead(); };
    deleteButton.onClick = [this] { deleteSelected(); };
    undoButton.onClick = [this] { doUndo (false); };
    redoButton.onClick = [this] { doUndo (true); };
    preRollLabel.setColour (juce::Label::textColourId, colours::textDim);
    preRollLabel.setFont (juce::FontOptions (12.0f));
    preRollLabel.setJustificationType (juce::Justification::centredRight);
    preRollBox.addItem ("sem", 1);
    preRollBox.addItem ("1 s", 2);
    preRollBox.addItem ("2 s", 3);
    preRollBox.addItem ("4 s", 4);
    preRollBox.setTooltip (utf8 ("Ao gravar a partir de um ponto, a música começa a tocar um pouco antes para você entrar no tempo. "
                                 "A gravação só substitui a partir do ponto escolhido."));
    {
        const double pr = settings.getDoubleValue ("preRollSeconds", 2.0);
        preRollBox.setSelectedId (pr >= 4.0 ? 4 : pr >= 2.0 ? 3 : pr >= 1.0 ? 2 : 1, juce::dontSendNotification);
    }
    preRollBox.onChange = [this]
    {
        const double v[] = { 0.0, 0.0, 1.0, 2.0, 4.0 };
        project.preRollSeconds = v[juce::jlimit (1, 4, preRollBox.getSelectedId())];
        settings.setValue ("preRollSeconds", project.preRollSeconds);
    };
    preRollBox.onChange();
    zoomIn.setTooltip ("Aproximar (tecla +, ou Ctrl + roda do mouse)");
    zoomOut.setTooltip ("Afastar (tecla -)");
    zoomFit.setTooltip ("Ver o projeto inteiro");
    zoomIn.onClick = [this] { setZoom (zoom * 2.0, viewStart + visibleSeconds() * 0.5); };
    zoomOut.onClick = [this] { setZoom (zoom * 0.5, viewStart + visibleSeconds() * 0.5); };
    zoomFit.onClick = [this] { setZoom (1.0, 0.0); };
    editHint.setColour (juce::Label::textColourId, colours::textDim);
    editHint.setFont (juce::FontOptions (11.5f));
    editHint.setText (utf8 ("Arraste um trecho para mover, as bordas para aparar. Para regravar a partir de um ponto: ● na faixa, clique no ponto e Gravar."),
                      juce::dontSendNotification);
    hScroll.setAutoHide (false);
    hScroll.addListener (this);
    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &splitButton, &deleteButton, &undoButton, &redoButton, &preRollLabel, &preRollBox, &zoomOut, &zoomIn, &zoomFit, &editHint, &hScroll })
        addAndMakeVisible (c);

    project.onChanged = [this] { needsRefresh = true; };
    startTimerHz (30);
}

StudioView::~StudioView()
{
    transposeJob.reset();
    project.onChanged = nullptr;
    for (auto& [f, t] : thumbs)
        t->removeChangeListener (this);
    if (refThumb != nullptr)
        refThumb->removeChangeListener (this);
}

juce::File StudioView::projectsRoot() const
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("Guitar Studio Pro")
        .getChildFile (utf8 ("Gravações"));
}

void StudioView::refreshProjectList()
{
    projectSelect.clear (juce::dontSendNotification);
    auto dirs = projectsRoot().findChildFiles (juce::File::findDirectories, false);
    dirs.sort();
    int id = 1;
    for (const auto& d : dirs)
    {
        projectSelect.addItem (d.getFileName(), id);
        if (d == project.getFolder())
            projectSelect.setSelectedId (id, juce::dontSendNotification);
        ++id;
    }
}

void StudioView::openInitialProject()
{
    const juce::File last (settings.getValue ("studioProject"));
    if (last.isDirectory())
        openProject (last);
    else
        openProject (projectsRoot().getChildFile ("Projeto 1"));
}

void StudioView::openProject (const juce::File& folder)
{
    juce::String err;
    if (! project.open (folder, err))
    {
        notify (err, true);
        refreshProjectList();
        return;
    }
    settings.setValue ("studioProject", folder.getFullPathName());
    armed = -1;
    selTrack = selClip = -1;
    zoom = 1.0;
    viewStart = 0.0;
    refreshProjectList();
    refresh();
    const auto n = project.getLastNotice();
    notify (n.isNotEmpty() ? n : utf8 ("Projeto \"") + folder.getFileName() + utf8 ("\" aberto."), n.isNotEmpty());
}

void StudioView::newProject()
{
    auto* w = new juce::AlertWindow (utf8 ("Novo projeto de gravação"), utf8 ("Nome do projeto (ex.: nome da música):"),
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", {});
    w->addButton ("Criar", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
    {
        if (result != 1)
            return;
        const auto name = juce::File::createLegalFileName (w->getTextEditorContents ("name").trim());
        if (name.isEmpty())
            return;
        openProject (projectsRoot().getChildFile (name));
    }), true);
    focusText (*w);
}

void StudioView::showProjectMenu()
{
    if (! project.isOpen())
        return;
    juce::PopupMenu m;
    m.addItem (1, "Renomear projeto...");
    m.addItem (2, "Abrir a pasta do projeto");
    m.addSeparator();
    m.addItem (3, utf8 ("Apagar projeto (vai para a lixeira)..."));
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (projectMenuButton), [this] (int r)
    {
        if (r == 1) renameProject();
        if (r == 2) project.getFolder().revealToUser();
        if (r == 3) deleteProject();
    });
}

void StudioView::renameProject()
{
    auto* w = new juce::AlertWindow ("Renomear projeto", "Novo nome do projeto:", juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", project.getFolder().getFileName());
    w->addButton ("Renomear", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    const auto oldName = project.getFolder().getFileName();
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, oldName] (int result)
    {
        if (result != 1 || w->getTextEditorContents ("name").trim() == oldName)
            return;
        juce::String err;
        reampingTrack = -1;
        const bool ok = project.rename (w->getTextEditorContents ("name"), err);
        if (project.isOpen())
            settings.setValue ("studioProject", project.getFolder().getFullPathName());
        refreshProjectList();
        refresh();
        if (ok)
            notify (utf8 ("Projeto renomeado para \"") + project.getFolder().getFileName() + "\".");
        else
            notify (err, true);
    }), true);
    focusText (*w);
}

void StudioView::deleteProject()
{
    const auto name = project.getFolder().getFileName();
    const auto options = juce::MessageBoxOptions{}.withIconType (juce::MessageBoxIconType::WarningIcon)
        .withTitle ("Apagar projeto")
        .withMessage (utf8 ("Mover o projeto \"") + name + utf8 ("\" para a lixeira? Todas as gravações dele vão junto (dá para recuperar pela lixeira)."))
        .withButton ("Apagar", 1).withButton ("Cancelar", 0).withAssociatedComponent (this);
    juce::AlertWindow::showAsync (options, [this, name] (int ok)
    {
        if (ok != 1)
            return;
        juce::String err;
        reampingTrack = -1;
        armed = -1;
        if (! project.moveToTrash (err))
        {
            notify (err, true);
            return;
        }
        auto dirs = projectsRoot().findChildFiles (juce::File::findDirectories, false);
        dirs.sort();
        openProject (dirs.isEmpty() ? projectsRoot().getChildFile ("Projeto 1") : dirs[0]);
        notify (utf8 ("Projeto \"") + name + utf8 ("\" foi para a lixeira."));
    });
}

void StudioView::showTakesMenu (int track)
{
    if (track < 0 || track >= (int) project.session().tracks.size())
        return;
    const auto& t = project.session().tracks[(size_t) track];
    auto labelOf = [] (const studio::TrackVersion& v)
    {
        if (v.label.isNotEmpty())
            return v.label;
        if (v.clips.empty())
            return utf8 ("(vazia)");
        return juce::File (v.clips.front().wetFile).getFileNameWithoutExtension().upToFirstOccurrenceOf ("_", false, false);
    };
    const auto cur = t.version();
    juce::PopupMenu m;
    m.addSectionHeader ("Take em uso: " + labelOf (cur));
    m.addItem (1, utf8 ("Carregar o timbre deste take na pedaleira"), cur.tone.isObject());
    if (! cur.tone.isObject())
        m.addItem (-1, utf8 ("(take gravado antes desta versão: sem timbre salvo)"), false);
    if (! t.history.empty())
    {
        m.addSeparator();
        m.addSectionHeader ("Takes anteriores");
        for (int k = (int) t.history.size() - 1; k >= 0; --k) // newest first
        {
            const auto& h = t.history[(size_t) k];
            juce::PopupMenu sub;
            sub.addItem (1000 + k, "Usar este take");
            sub.addItem (2000 + k, "Carregar o timbre dele na pedaleira", h.tone.isObject());
            m.addSubMenu (labelOf (h), sub);
        }
    }
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (headers[track]->takes), [this, track] (int r)
    {
        if (track >= (int) project.session().tracks.size())
            return;
        const auto& tr = project.session().tracks[(size_t) track];
        auto loadTone = [this] (const juce::var& tone, const juce::String& what)
        {
            if (onLoadTone != nullptr && tone.isObject())
            {
                onLoadTone (tone);
                notify (utf8 ("Timbre de \"") + what + utf8 ("\" carregado na pedaleira."));
            }
        };
        if (r == 1)
            loadTone (tr.tone, tr.takeLabel.isNotEmpty() ? tr.takeLabel : tr.name);
        else if (r >= 2000 && r - 2000 < (int) tr.history.size())
            loadTone (tr.history[(size_t) (r - 2000)].tone, tr.history[(size_t) (r - 2000)].label);
        else if (r >= 1000 && r - 1000 < (int) tr.history.size())
        {
            reampingTrack = -1;
            selTrack = selClip = -1;
            project.useTake (track, r - 1000);
            notify (utf8 ("Take trocado na ") + project.session().tracks[(size_t) track].name + utf8 (". O anterior continua na lista de takes."));
        }
    });
}

void StudioView::refresh()
{
    needsRefresh = false;
    headers.clear();

    auto& s = project.session();
    if (armed >= (int) s.tracks.size())
        armed = -1;
    if (selTrack >= (int) s.tracks.size() || selClip >= (int) (selTrack >= 0 ? s.tracks[(size_t) selTrack].clips.size() : 0))
        selTrack = selClip = -1;
    for (int i = 0; i < (int) s.tracks.size(); ++i)
    {
        const auto& t = s.tracks[(size_t) i];
        auto* h = headers.add (new TrackHeader());
        h->name.setText (t.name, juce::dontSendNotification);
        h->mute.setToggleState (t.mute, juce::dontSendNotification);
        h->solo.setToggleState (t.solo, juce::dontSendNotification);
        h->volume.setValue (t.volumeDb, juce::dontSendNotification);
        h->pan.setValue (t.pan, juce::dontSendNotification);
        h->arm.setToggleState (armed == i, juce::dontSendNotification);
        h->selected = armed == i;
        h->reamp.setEnabled (t.hasDi());
        h->takes.setButtonText (t.history.empty() ? "Takes" : "Takes " + juce::String ((int) t.history.size() + 1));
        h->takes.onClick = [this, i] { showTakesMenu (i); };

        h->name.onTextChange = [this, i, h]
        {
            project.session().tracks[(size_t) i].name = h->name.getText().trim().isEmpty() ? "Faixa " + juce::String (i + 1) : h->name.getText().trim();
            project.save();
        };
        h->arm.onClick = [this, i]
        {
            armed = (armed == i) ? -1 : i;
            for (int k = 0; k < headers.size(); ++k)
            {
                headers[k]->arm.setToggleState (armed == k, juce::dontSendNotification);
                headers[k]->selected = armed == k;
                headers[k]->repaint();
            }
        };
        h->mute.onClick = [this, i, h] { project.session().tracks[(size_t) i].mute = h->mute.getToggleState(); project.pushMixer(); project.save(); repaint(); };
        h->solo.onClick = [this, i, h] { project.session().tracks[(size_t) i].solo = h->solo.getToggleState(); project.pushMixer(); project.save(); repaint(); };
        h->volume.onValueChange = [this, i, h] { project.session().tracks[(size_t) i].volumeDb = (float) h->volume.getValue(); project.pushMixer(); };
        h->pan.onValueChange = [this, i, h] { project.session().tracks[(size_t) i].pan = (float) h->pan.getValue(); project.pushMixer(); };
        h->volume.onDragEnd = h->pan.onDragEnd = [this] { project.save(); };
        h->reamp.onClick = [this, i]
        {
            if (checkAudio != nullptr)
                if (const auto problem = checkAudio(); problem.isNotEmpty())
                {
                    notify (problem, true);
                    return;
                }
            if (reampingTrack == i)
            {
                project.stop(); // cancel: the track keeps its previous sound
                return;
            }
            juce::String err;
            if (project.reamp (i, err))
            {
                reampingTrack = i;
                takeStartSeconds = (double) engine.getPosition() / engine.getSampleRate();
            }
            if (reampingTrack == i)
                notify (utf8 ("Reamp da ") + project.session().tracks[(size_t) i].name
                        + utf8 (": tocando a gravação limpa pelo amp e pedais atuais. Para quando a faixa terminar."));
            else
                notify (err, true);
        };
        h->remove.onClick = [this, i]
        {
            const auto name = project.session().tracks[(size_t) i].name;
            const auto options = juce::MessageBoxOptions{}.withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Apagar faixa").withMessage (utf8 ("Apagar \"") + name + utf8 ("\" do projeto? Os arquivos de áudio continuam na pasta Takes.")).withButton ("Apagar", 1).withButton ("Cancelar", 0).withAssociatedComponent (this);
            juce::AlertWindow::showAsync (options, [this, i] (int ok)
            {
                if (ok == 1)
                {
                    if (armed == i)
                        armed = -1;
                    project.removeTrack (i);
                }
            });
        };
        addAndMakeVisible (h);
        for (const auto& c : t.clips)
            thumbFor (c.wetFile);
    }

    if (refThumb != nullptr)
        refThumb->removeChangeListener (this);
    refThumb.reset();
    if (s.backingFile.isNotEmpty())
    {
        const juce::File f (s.backingFile);
        refName.setText (f.getFileName(), juce::dontSendNotification);
        refThumb = std::make_unique<juce::AudioThumbnail> (512, project.getFormats(), thumbCache);
        if (f.existsAsFile())
            refThumb->setSource (new juce::FileInputSource (f));
        refThumb->addChangeListener (this);
    }
    else
    {
        refName.setText (utf8 ("Sem música de referência. Carregue uma música (ou arraste o arquivo para cá) para tocar junto."), juce::dontSendNotification);
    }
    refRemove.setEnabled (s.backingFile.isNotEmpty());
    refKey.setEnabled (s.backingFile.isNotEmpty());
    if (transposeJob == nullptr)
    {
        refKey.setSelectedId (s.backingTranspose + 13, juce::dontSendNotification);
        // the transposed copy went missing (deleted, or the project came from another computer): make it again
        if (s.backingFile.isNotEmpty() && s.backingTranspose != 0 && project.backingPlayFile() == juce::File (s.backingFile)
            && juce::File (s.backingFile).existsAsFile())
            startTranspose (s.backingTranspose);
    }
    refVolume.setValue (s.backingVolumeDb, juce::dontSendNotification);
    refMute.setToggleState (s.backingMute, juce::dontSendNotification);
    clickToggle.setToggleState (s.clickOn, juce::dontSendNotification);
    clickVolume.setValue (s.clickVolumeDb, juce::dontSendNotification);

    if (project.getLastNotice().isNotEmpty())
        notify (project.getLastNotice(), project.getLastNotice().contains (utf8 ("Atenção")) || project.getLastNotice().contains (utf8 ("não")));

    lastViewSeconds = 0.0;
    updateEditButtons();
    resized();
    repaint();
}

juce::AudioThumbnail* StudioView::thumbFor (const juce::String& wetFile)
{
    if (wetFile.isEmpty())
        return nullptr;
    auto& th = thumbs[wetFile];
    if (th == nullptr)
    {
        th = std::make_unique<juce::AudioThumbnail> (256, project.getFormats(), thumbCache);
        const auto f = project.fileFor (wetFile);
        if (f.existsAsFile())
            th->setSource (new juce::FileInputSource (f));
        th->addChangeListener (this);
    }
    return th.get();
}

void StudioView::changeListenerCallback (juce::ChangeBroadcaster*) { repaint (tracksArea.getUnion (refArea)); }

bool StudioView::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (! project.isOpen())
        return false;
    for (const auto& f : files)
        if (project.getFormats().findFormatForFileExtension (juce::File (f).getFileExtension()) != nullptr)
            return true;
    return false;
}

void StudioView::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    repaint();
    for (const auto& path : files)
    {
        const juce::File f (path);
        if (project.getFormats().findFormatForFileExtension (f.getFileExtension()) == nullptr)
            continue;
        if (engine.getState() == StudioEngine::State::recording || engine.getState() == StudioEngine::State::reamping)
        {
            notify (utf8 ("Pare a gravação antes de trocar a música de referência."), true);
            return;
        }
        transposeJob.reset();
        juce::String err;
        if (project.setBacking (f, err))
            notify (utf8 ("Música de referência: ") + f.getFileName());
        else
            notify (err, true);
        return;
    }
}

void StudioView::startTranspose (int st)
{
    auto& s = project.session();
    if (s.backingFile.isEmpty())
        return;
    transposeJob.reset(); // a new choice cancels one being prepared
    juce::String err;
    const auto target = project.transposedFileFor (st);
    if (st == 0 || target.existsAsFile())
    {
        if (project.setBackingTranspose (st, err))
            notify (utf8 ("Música de referência no tom ") + studio::describeSemitones (st) + ".");
        else
            notify (err, true);
        return;
    }
    if (engine.getState() == StudioEngine::State::recording || engine.getState() == StudioEngine::State::reamping)
    {
        refKey.setSelectedId (s.backingTranspose + 13, juce::dontSendNotification);
        notify (utf8 ("Pare a gravação antes de mudar o tom."), true);
        return;
    }
    transposeJob = std::make_unique<TransposeJob> (juce::File (s.backingFile), target, st);
    notify (utf8 ("Preparando a música no tom ") + studio::describeSemitones (st) + "... 0%");
}

void StudioView::checkTranspose()
{
    if (transposeJob == nullptr)
        return;
    const auto st = transposeJob->semitones;
    if (! transposeJob->done)
    {
        notify (utf8 ("Preparando a música no tom ") + studio::describeSemitones (st) + "... "
                + juce::String (juce::roundToInt (transposeJob->progress * 100.0)) + "%");
        return;
    }
    const bool ok = transposeJob->ok;
    const auto err = transposeJob->error;
    const auto source = transposeJob->in;
    transposeJob.reset();
    auto& s = project.session();
    if (source != juce::File (s.backingFile))
        return; // the reference music changed meanwhile
    juce::String e;
    if (! ok)
    {
        refKey.setSelectedId (s.backingTranspose + 13, juce::dontSendNotification);
        notify (err, true);
    }
    else if (project.setBackingTranspose (st, e))
        notify (utf8 ("Música de referência no tom ") + studio::describeSemitones (st) + utf8 (" (andamento igual ao original)."));
    else
        notify (e, true);
}

void StudioView::notify (const juce::String& text, bool error)
{
    noticeLabel.setText (text, juce::dontSendNotification);
    noticeLabel.setColour (juce::Label::textColourId, error ? recordRed.brighter (0.3f) : colours::textDim);
}

bool StudioView::togglePlay()
{
    if (engine.getState() == StudioEngine::State::stopped)
        project.play();
    else
        project.stop();
    updateTransportButtons();
    return true;
}

void StudioView::startRecording()
{
    if (engine.getState() == StudioEngine::State::recording)
    {
        project.stop();
        return;
    }
    if (checkAudio != nullptr)
        if (const auto problem = checkAudio(); problem.isNotEmpty())
        {
            notify (problem, true);
            return;
        }
    juce::String err;
    if (engine.getState() != StudioEngine::State::stopped)
        project.stop();
    takeStartSeconds = (double) engine.getPosition() / engine.getSampleRate();
    if (project.record (armed, err))
        notify (armed >= 0 ? utf8 ("Gravando na ") + project.session().tracks[(size_t) armed].name + utf8 (" a partir de ") + formatTime (takeStartSeconds)
                                 + utf8 (" (o que vem antes fica como estava). Parar ou espaço para terminar.")
                           : utf8 ("Gravando numa faixa nova... (Parar ou espaço para terminar)"));
    else
        notify (err, true);
    updateTransportButtons();
}

void StudioView::exportMix()
{
    if (! project.isOpen())
        return;
    project.stop();
    chooser = std::make_unique<juce::FileChooser> ("Exportar mix", project.getFolder().getChildFile ("Mix.wav"), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == juce::File())
            return;
        if (! f.hasFileExtension ("wav"))
            f = f.withFileExtension ("wav");
        juce::String err;
        float peak = 0.0f;
        const bool master = masterToggle.getToggleState();
        const studio::MasterSettings ms;
        studio::MasterReport report;
        if (! project.exportMix (f, err, &peak, master ? &ms : nullptr, &report))
        {
            notify (err, true);
            return;
        }
        auto num = [] (double v) { return juce::String (v, 1).replaceCharacter ('.', ','); };
        if (master && report.outputLufs > -70.0)
        {
            juce::String text = "Mix exportado e masterizado: " + f.getFileName() + " (" + num (report.outputLufs) + " LUFS, pico "
                                + num (report.outputTruePeakDb) + " dBTP)";
            if (! report.reachedTarget)
                text += utf8 (". A mixagem é muito dinâmica: parou em ") + num (report.outputLufs)
                        + utf8 (" LUFS para não esmagar o som. Suba as partes baixas e exporte de novo.");
            notify (text, ! report.reachedTarget);
            return;
        }
        const auto peakDb = juce::Decibels::gainToDecibels (peak, -100.0f);
        notify ("Mix exportado: " + f.getFileName() + " (pico " + juce::String (peakDb, 1) + " dBFS)"
                    + (peak >= 1.0f ? utf8 (". Passou de 0 dB e vai distorcer: abaixe os volumes das faixas ou ligue Masterizar.") : juce::String()),
                peak >= 1.0f);
    });
}

void StudioView::chooseReference()
{
    if (! project.isOpen())
        return;
    chooser = std::make_unique<juce::FileChooser> (utf8 ("Música de referência"),
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   project.getFormats().getWildcardForAllFormats());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f == juce::File())
            return;
        juce::String err;
        if (project.setBacking (f, err))
            notify (utf8 ("Música de referência: ") + f.getFileName());
        else
            notify (err, true);
    });
}

void StudioView::updateTransportButtons()
{
    const auto st = engine.getState();
    const bool rec = st == StudioEngine::State::recording, reamping = st == StudioEngine::State::reamping;
    playButton.setButtonText (st == StudioEngine::State::playing ? "Pausar" : "Tocar");
    recordButton.setButtonText (rec ? "Parar REC" : "Gravar");
    const bool blink = std::fmod (juce::Time::getMillisecondCounterHiRes() * 0.001, 1.0) < 0.5;
    recordButton.setColour (juce::TextButton::buttonColourId, rec ? (blink ? recordRed : recordRed.darker (0.3f)) : recordRed.darker (0.6f));
    if (! reamping)
        reampingTrack = -1;
    for (int i = 0; i < headers.size(); ++i)
        headers[i]->reamp.setButtonText (i == reampingTrack ? "Parar" : "Reamp");
}

// ---------------------------------------------------------------- geometry
double StudioView::viewSeconds() const
{
    const double rate = engine.getSampleRate();
    const double len = (double) project.lengthSamples() / rate;
    const double pos = (double) engine.getPosition() / rate;
    const double ref = refThumb != nullptr ? refThumb->getTotalLength() : 0.0;
    return juce::jmax (juce::jmax (30.0, len * 1.1, ref * 1.02), pos + 5.0, lastViewSeconds);
}

double StudioView::visibleSeconds() const
{
    return viewSeconds() / zoom;
}

float StudioView::timeToX (double seconds) const
{
    const auto a = lanesArea();
    return (float) a.getX() + (float) ((seconds - viewStart) / visibleSeconds()) * (float) a.getWidth();
}

double StudioView::xToTime (float x) const
{
    const auto a = lanesArea();
    return juce::jmax (0.0, viewStart + (double) (x - (float) a.getX()) / (double) juce::jmax (1, a.getWidth()) * visibleSeconds());
}

juce::Rectangle<int> StudioView::lanesArea() const
{
    return tracksArea.withTrimmedLeft (headerWidth);
}

juce::Rectangle<int> StudioView::laneRect (int i) const
{
    const auto a = lanesArea();
    return { a.getX(), a.getY() + rulerHeight + i * laneHeight, a.getWidth(), laneHeight - 4 };
}

void StudioView::setZoom (double newZoom, double anchorSeconds)
{
    const double oldVisible = visibleSeconds();
    const double frac = oldVisible > 0.0 ? (anchorSeconds - viewStart) / oldVisible : 0.0;
    zoom = juce::jlimit (1.0, 256.0, newZoom);
    viewStart = anchorSeconds - frac * visibleSeconds();
    updateScrollBar();
    repaint();
}

void StudioView::updateScrollBar()
{
    const double total = viewSeconds(), visible = visibleSeconds();
    viewStart = juce::jlimit (0.0, juce::jmax (0.0, total - visible), viewStart);
    hScroll.setRangeLimits (0.0, total, juce::dontSendNotification);
    hScroll.setCurrentRange (viewStart, visible, juce::dontSendNotification);
    hScroll.setVisible (zoom > 1.0);
    zoomOut.setEnabled (zoom > 1.0);
    zoomFit.setEnabled (zoom > 1.0);
}

void StudioView::scrollBarMoved (juce::ScrollBar*, double newRangeStart)
{
    viewStart = newRangeStart;
    repaint();
}

void StudioView::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    auto top = r.removeFromTop (30);
    projectSelect.setBounds (top.removeFromLeft (200));
    top.removeFromLeft (4);
    newProjectButton.setBounds (top.removeFromLeft (100));
    top.removeFromLeft (4);
    projectMenuButton.setBounds (top.removeFromLeft (86));
    top.removeFromLeft (20);
    toStartButton.setBounds (top.removeFromLeft (36));
    top.removeFromLeft (4);
    playButton.setBounds (top.removeFromLeft (70));
    top.removeFromLeft (4);
    stopButton.setBounds (top.removeFromLeft (62));
    top.removeFromLeft (4);
    recordButton.setBounds (top.removeFromLeft (90));
    top.removeFromLeft (8);
    timeLabel.setBounds (top.removeFromLeft (100));
    exportButton.setBounds (top.removeFromRight (110));
    top.removeFromRight (2);
    masterToggle.setBounds (top.removeFromRight (100));
    top.removeFromRight (6);
    latencyButton.setBounds (top.removeFromRight (90));
    top.removeFromRight (16);
    clickVolume.setBounds (top.removeFromRight (90).reduced (0, 5));
    clickToggle.setBounds (top.removeFromRight (104));

    r.removeFromTop (6);
    editBar = r.removeFromTop (24);
    {
        auto e = editBar;
        splitButton.setBounds (e.removeFromLeft (84));
        e.removeFromLeft (4);
        deleteButton.setBounds (e.removeFromLeft (100));
        e.removeFromLeft (12);
        undoButton.setBounds (e.removeFromLeft (76));
        e.removeFromLeft (4);
        redoButton.setBounds (e.removeFromLeft (70));
        e.removeFromLeft (12);
        preRollLabel.setBounds (e.removeFromLeft (56));
        e.removeFromLeft (4);
        preRollBox.setBounds (e.removeFromLeft (64));
        zoomFit.setBounds (e.removeFromRight (48));
        e.removeFromRight (4);
        zoomIn.setBounds (e.removeFromRight (26));
        e.removeFromRight (2);
        zoomOut.setBounds (e.removeFromRight (26));
        e.removeFromRight (8);
        editHint.setBounds (e.withTrimmedLeft (12));
    }

    r.removeFromTop (6);
    noticeLabel.setBounds (r.removeFromBottom (20));
    r.removeFromBottom (2);

    refArea = r.removeFromTop (refHeight);
    {
        auto h = refArea.withWidth (headerWidth - 6).reduced (6, 4);
        auto row1 = h.removeFromTop (22);
        refButton.setBounds (row1.removeFromLeft (150));
        row1.removeFromLeft (4);
        refRemove.setBounds (row1.removeFromLeft (64));
        row1.removeFromLeft (4);
        refMute.setBounds (row1);
        auto row2 = h.removeFromBottom (18);
        row2.removeFromLeft (24);
        refVolume.setBounds (row2.removeFromLeft (96));
        row2.removeFromLeft (6);
        refKey.setBounds (row2.withTrimmedTop (-2));
        refName.setBounds (refArea.withTrimmedLeft (headerWidth).reduced (6, 3).removeFromTop (16)
                               .withWidth (juce::jmin (refArea.getWidth() - headerWidth - 12,
                                                       juce::GlyphArrangement::getStringWidthInt (refName.getFont(), refName.getText()) + 16)));
    }
    r.removeFromTop (6);
    tracksArea = r;

    const int lanes = juce::jmax (4, headers.size() + 1);
    laneHeight = juce::jlimit (40, 62, (tracksArea.getHeight() - rulerHeight - 14) / juce::jmin (lanes, studio::maxTracks));
    for (int i = 0; i < headers.size(); ++i)
    {
        const auto lane = laneRect (i);
        headers[i]->setBounds (tracksArea.getX(), lane.getY(), headerWidth - 6, lane.getHeight());
    }
    const auto last = laneRect (juce::jmin (studio::maxTracks, headers.size() + 1) - 1);
    hScroll.setBounds (lanesArea().getX(), last.getBottom() + 3, lanesArea().getWidth(), 10);
    updateScrollBar();
}

// ---------------------------------------------------------------- editing
std::pair<double, double> StudioView::shownRange (int track, int clip) const
{
    const auto& c = project.session().tracks[(size_t) track].clips[(size_t) clip];
    double a = c.start(), b = c.end();
    if (dragging && drag.track == track && drag.clip == clip)
    {
        if (drag.part == Hit::body)       { a += dragDelta; b += dragDelta; }
        else if (drag.part == Hit::left)  a = dragDelta;
        else if (drag.part == Hit::right) b = dragDelta;
    }
    return { a, b };
}

StudioView::Hit StudioView::hitTest (juce::Point<int> p) const
{
    Hit h;
    const auto& tracks = project.session().tracks;
    for (int i = 0; i < (int) tracks.size(); ++i)
    {
        const auto lane = laneRect (i);
        if (p.y < lane.getY() || p.y >= lane.getBottom() || p.x < lane.getX())
            continue;
        h.track = i;
        const auto& clips = tracks[(size_t) i].clips;
        for (int k = 0; k < (int) clips.size(); ++k)
        {
            const float x0 = timeToX (clips[(size_t) k].start()), x1 = timeToX (clips[(size_t) k].end());
            const float edge = juce::jmin (7.0f, (x1 - x0) * 0.3f);
            if ((float) p.x >= x0 - 1.0f && (float) p.x <= x1 + 1.0f)
            {
                h.clip = k;
                h.part = (float) p.x <= x0 + edge ? Hit::left : (float) p.x >= x1 - edge ? Hit::right : Hit::body;
                return h;
            }
        }
        return h;
    }
    return h;
}

int StudioView::editTrack() const
{
    if (selTrack >= 0 && selTrack < (int) project.session().tracks.size())
        return selTrack;
    if (armed >= 0)
        return armed;
    return project.session().tracks.size() == 1 ? 0 : -1;
}

void StudioView::selectClipAt (int track, double startSeconds)
{
    selTrack = selClip = -1;
    if (track < 0 || track >= (int) project.session().tracks.size())
        return;
    const auto& clips = project.session().tracks[(size_t) track].clips;
    for (int k = 0; k < (int) clips.size(); ++k)
        if (std::abs (clips[(size_t) k].start() - startSeconds) < 1.0e-4)
        {
            selTrack = track;
            selClip = k;
        }
}

void StudioView::splitAtPlayhead()
{
    if (engine.getState() == StudioEngine::State::recording || engine.getState() == StudioEngine::State::reamping)
        return;
    const int t = editTrack();
    if (t < 0)
    {
        notify (utf8 ("Clique num trecho da faixa que quer cortar, coloque o cursor no ponto e aperte S."), true);
        return;
    }
    const double at = (double) engine.getPosition() / engine.getSampleRate();
    if (project.splitClip (t, at))
    {
        selectClipAt (t, at);
        notify (utf8 ("Cortado em ") + formatTime (at) + utf8 (" na ") + project.session().tracks[(size_t) t].name + ".");
    }
    else
        notify (utf8 ("Não há áudio da ") + project.session().tracks[(size_t) t].name + utf8 (" no cursor para cortar."), true);
    updateEditButtons();
}

void StudioView::deleteSelected()
{
    if (selTrack < 0 || selClip < 0 || engine.getState() == StudioEngine::State::recording)
        return;
    const auto t = selTrack;
    if (project.deleteClip (selTrack, selClip))
        notify (utf8 ("Trecho apagado da ") + project.session().tracks[(size_t) t].name + utf8 (". Ctrl+Z desfaz."));
    selTrack = selClip = -1;
    updateEditButtons();
}

void StudioView::doUndo (bool redo)
{
    if (engine.getState() == StudioEngine::State::recording || engine.getState() == StudioEngine::State::reamping)
        return;
    selTrack = selClip = -1;
    if (redo ? project.redo() : project.undo())
        notify (redo ? utf8 ("Refeito.") : utf8 ("Desfeito."));
    updateEditButtons();
}

void StudioView::updateEditButtons()
{
    const bool busy = engine.getState() == StudioEngine::State::recording || engine.getState() == StudioEngine::State::reamping;
    undoButton.setEnabled (! busy && project.canUndo());
    redoButton.setEnabled (! busy && project.canRedo());
    deleteButton.setEnabled (! busy && selTrack >= 0 && selClip >= 0);
    splitButton.setEnabled (! busy && ! project.session().tracks.empty());
}

void StudioView::showClipMenu (int track, int clip, double at)
{
    juce::PopupMenu m;
    m.addItem (1, utf8 ("Cortar aqui (") + formatTime (at) + ")");
    m.addItem (2, "Apagar este trecho");
    const auto& c = project.session().tracks[(size_t) track].clips[(size_t) clip];
    m.addItem (3, utf8 ("Carregar o timbre deste trecho na pedaleira"), c.tone.isObject() && onLoadTone != nullptr);
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [this, track, clip, at] (int r)
    {
        if (track >= (int) project.session().tracks.size() || clip >= (int) project.session().tracks[(size_t) track].clips.size())
            return;
        if (r == 1)
        {
            project.seek ((juce::int64) std::llround (at * engine.getSampleRate()));
            selTrack = track;
            splitAtPlayhead();
        }
        else if (r == 2)
        {
            selTrack = track;
            selClip = clip;
            deleteSelected();
        }
        else if (r == 3)
        {
            onLoadTone (project.session().tracks[(size_t) track].clips[(size_t) clip].tone);
            notify (utf8 ("Timbre do trecho carregado na pedaleira."));
        }
    });
}

bool StudioView::editKey (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
    const int code = key.getKeyCode();
    if (mods.isCommandDown() && (code == 'Z' || code == 'z'))
    {
        doUndo (mods.isShiftDown());
        return true;
    }
    if (mods.isCommandDown() && (code == 'Y' || code == 'y'))
    {
        doUndo (true);
        return true;
    }
    if (mods.isCommandDown() || mods.isAltDown())
        return false;
    if (c == 's')
    {
        splitAtPlayhead();
        return true;
    }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        deleteSelected();
        return true;
    }
    if (c == '+' || c == '=')
    {
        setZoom (zoom * 2.0, (double) engine.getPosition() / engine.getSampleRate());
        return true;
    }
    if (c == '-')
    {
        setZoom (zoom * 0.5, (double) engine.getPosition() / engine.getSampleRate());
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- drawing
void StudioView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    const double rate = engine.getSampleRate();
    const auto st = engine.getState();
    const auto lanes = lanesArea();
    const double viewEnd = viewStart + visibleSeconds();

    // draws the part of a sound file shown on the timeline between a and b
    // (fileAt: timeline time of the file's first sample)
    auto drawWave = [&] (juce::AudioThumbnail& th, juce::Rectangle<int> lane, double a, double b, double fileAt)
    {
        const double len = th.getTotalLength();
        a = juce::jmax (a, viewStart, fileAt);
        b = juce::jmin (b, viewEnd, fileAt + len);
        if (b <= a || len <= 0.0)
            return;
        const int x0 = juce::roundToInt (timeToX (a)), x1 = juce::roundToInt (timeToX (b));
        if (x1 > x0)
            th.drawChannels (g, juce::Rectangle<int> (x0, lane.getY(), x1 - x0, lane.getHeight()), a - fileAt, b - fileAt, 1.0f);
    };

    // reference music lane
    {
        auto head = refArea.withWidth (headerWidth - 6).toFloat();
        g.setColour (colours::panel);
        g.fillRoundedRectangle (head, 5.0f);
        g.setColour (colours::textDim);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("VOL", refArea.withWidth (headerWidth - 6).reduced (6, 4).removeFromBottom (18).withWidth (24), juce::Justification::centredLeft);
        const auto wave = refArea.withTrimmedLeft (headerWidth);
        g.setColour (laneBg);
        g.fillRoundedRectangle (wave.toFloat(), 4.0f);
        if (refThumb != nullptr && refThumb->getTotalLength() > 0.0)
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (wave);
            const float x0 = timeToX (0.0), x1 = timeToX (refThumb->getTotalLength());
            g.setColour (juce::Colour (0xff2d4636));
            g.fillRoundedRectangle (x0, (float) wave.getY() + 2.0f, x1 - x0, (float) wave.getHeight() - 4.0f, 3.0f);
            g.setColour (juce::Colour (0xff8fd0a0).withAlpha (project.session().backingMute ? 0.3f : 0.85f));
            drawWave (*refThumb, wave.reduced (0, 4), 0.0, refThumb->getTotalLength(), 0.0);
        }
    }

    const int nTracks = (int) project.session().tracks.size();
    const int nLanes = juce::jmin (studio::maxTracks, nTracks + 1);

    // ruler
    {
        const auto ruler = lanes.withHeight (rulerHeight);
        g.setColour (colours::panel);
        g.fillRect (ruler);
        const double secs = visibleSeconds();
        const double pxPerSec = lanes.getWidth() / secs;
        double step = 300.0;
        for (double s : { 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0 })
            if (s * pxPerSec >= 60.0) { step = s; break; }
        g.setFont (juce::FontOptions (10.0f));
        for (double t = std::ceil (viewStart / step - 1.0e-9) * step; t <= viewEnd; t += step)
        {
            const float x = timeToX (t);
            g.setColour (colours::panelEdge);
            g.drawVerticalLine ((int) x, (float) ruler.getY(), (float) laneRect (nLanes - 1).getBottom());
            g.setColour (colours::textDim);
            if (x < (float) ruler.getRight() - 30.0f)
                g.drawText (step < 1.0 ? formatTime (t) : formatTime (t).upToLastOccurrenceOf (".", false, false),
                            (int) x + 3, ruler.getY(), 50, rulerHeight, juce::Justification::centredLeft);
        }
    }

    // track lanes
    bool anySolo = false;
    for (const auto& other : project.session().tracks)
        anySolo = anySolo || other.solo;
    const int recLane = st == StudioEngine::State::recording ? (armed >= 0 ? armed : nTracks) : -1;
    for (int i = 0; i < nLanes; ++i)
    {
        const auto lane = laneRect (i);
        g.setColour (laneBg.withAlpha (0.85f));
        g.fillRoundedRectangle (lane.toFloat(), 4.0f);
        if (i < nTracks)
        {
            const auto& t = project.session().tracks[(size_t) i];
            const bool audible = ! t.mute && (! anySolo || t.solo);
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (lane);
            for (int k = 0; k < (int) t.clips.size(); ++k)
            {
                const auto& c = t.clips[(size_t) k];
                const auto [a, b] = shownRange (i, k);
                const bool sel = i == selTrack && k == selClip;
                const bool moving = dragging && drag.track == i && drag.clip == k;
                const float x0 = timeToX (a), x1 = timeToX (b);
                if (x1 < (float) lane.getX() || x0 > (float) lane.getRight())
                    continue;
                const juce::Rectangle<float> box (x0, (float) lane.getY() + 2.0f, juce::jmax (1.0f, x1 - x0), (float) lane.getHeight() - 4.0f);
                g.setColour ((sel ? clipColour.brighter (0.25f) : clipColour).withAlpha (audible ? (moving ? 0.8f : 1.0f) : 0.4f));
                g.fillRoundedRectangle (box, 3.0f);
                if (auto* th = thumbFor (c.wetFile))
                {
                    g.setColour (waveColour.withAlpha (audible ? 0.9f : 0.3f));
                    // file position follows the clip while moving; trims show the file in place
                    const double shift = drag.part == Hit::body && moving ? dragDelta : 0.0;
                    drawWave (*th, lane.reduced (0, 3), a, b, c.wetStart + c.offset + shift);
                }
                g.setColour (sel ? colours::accent : colours::panelEdge.brighter (0.3f));
                g.drawRoundedRectangle (box, 3.0f, sel ? 1.6f : 0.8f);
                if (x1 - x0 > 50.0f)
                {
                    g.setColour (colours::text.withAlpha (0.6f));
                    g.setFont (juce::FontOptions (10.0f));
                    g.drawText (c.wetFile.contains ("reamp") ? "reamp" : c.label, (int) x0 + 4, lane.getY() + 2,
                                juce::jmin (120, (int) (x1 - x0) - 8), 12, juce::Justification::left);
                }
            }
        }
        else if (i == nTracks && recLane != i)
        {
            g.setColour (colours::textDim);
            g.setFont (juce::FontOptions (12.0f));
            g.drawText (utf8 ("Aperte Gravar (ou R) para gravar uma faixa nova. Para regravar a partir de um ponto, clique no ● da faixa e no ponto."),
                        lane.reduced (12, 0), juce::Justification::centredLeft);
        }
    }

    // take in progress (from the punch-in point; nothing during the pre-roll)
    const int takeLane = recLane >= 0 ? recLane : (st == StudioEngine::State::reamping ? reampingTrack : -1);
    if (takeLane >= 0)
    {
        const auto r = laneRect (takeLane);
        const double now = (double) engine.getPosition() / rate;
        const float x0 = timeToX (takeStartSeconds), x1 = timeToX (now);
        const auto c = recLane >= 0 ? recordRed : colours::accent;
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r);
        if (now >= takeStartSeconds)
        {
            g.setColour (c.withAlpha (0.45f));
            g.fillRoundedRectangle (x0, (float) r.getY() + 2.0f, juce::jmax (2.0f, x1 - x0), (float) r.getHeight() - 4.0f, 3.0f);
            g.setColour (juce::Colours::white);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (recLane >= 0 ? "REC" : "REAMP", (int) x0 + 6, r.getY() + 3, 60, 14, juce::Justification::left);
        }
        else
        {
            g.setColour (c.withAlpha (0.8f));
            g.drawVerticalLine ((int) x0, (float) r.getY(), (float) r.getBottom());
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (utf8 ("pré-roll ") + juce::String (takeStartSeconds - now, 1) + " s", (int) x0 - 110, r.getY() + 3, 104, 14,
                        juce::Justification::right);
        }
    }

    // playhead
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (lanes.getUnion (refArea.withTrimmedLeft (headerWidth)));
        const float x = timeToX ((double) engine.getPosition() / rate);
        g.setColour (st == StudioEngine::State::stopped ? colours::accent.withAlpha (0.7f) : colours::accent);
        g.drawLine (x, (float) refArea.getY(), x, (float) laneRect (nLanes - 1).getBottom(), 1.6f);
        juce::Path tri;
        tri.addTriangle (x - 5.0f, (float) lanes.getY(), x + 5.0f, (float) lanes.getY(), x, (float) lanes.getY() + 7.0f);
        g.fillPath (tri);
    }

    if (dropHover)
    {
        const auto r = refArea.getUnion (tracksArea).toFloat();
        g.setColour (colours::accent.withAlpha (0.12f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (colours::accent);
        g.drawRoundedRectangle (r.reduced (1.0f), 6.0f, 2.0f);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (utf8 ("Solte para usar como música de referência"), r.toNearestInt(), juce::Justification::centred);
    }
}

// ---------------------------------------------------------------- mouse
void StudioView::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    dragging = false;
    drag = {};
    const bool inWaves = p.x >= lanesArea().getX() && (tracksArea.contains (p) || refArea.contains (p));
    if (! inWaves)
        return;
    const bool busy = engine.getState() == StudioEngine::State::recording || engine.getState() == StudioEngine::State::reamping;
    const auto h = busy ? Hit {} : hitTest (p);
    if (h.clip >= 0)
    {
        selTrack = h.track;
        selClip = h.clip;
        if (e.mods.isPopupMenu())
        {
            showClipMenu (h.track, h.clip, xToTime ((float) p.x));
            updateEditButtons();
            repaint();
            return;
        }
        drag = h;
        const auto& c = project.session().tracks[(size_t) h.track].clips[(size_t) h.clip];
        dragAnchorSeconds = xToTime ((float) p.x);
        dragDelta = h.part == Hit::body ? 0.0 : h.part == Hit::left ? c.start() : c.end();
    }
    else
    {
        selTrack = h.track; // an empty spot of a lane chooses the track for "cut" too
        selClip = -1;
    }
    updateEditButtons();
    if (h.clip < 0) // on a clip the cursor moves on release, unless it was dragged
    {
        project.seek ((juce::int64) (xToTime ((float) p.x) * engine.getSampleRate()));
        updateTransportButtons();
    }
    repaint();
}

void StudioView::mouseDrag (const juce::MouseEvent& e)
{
    if (drag.clip < 0 || drag.part == Hit::none)
        return;
    if (! dragging && e.getDistanceFromDragStart() < 4)
        return;
    dragging = true;
    const auto& c = project.session().tracks[(size_t) drag.track].clips[(size_t) drag.clip];
    const double t = xToTime ((float) e.x);
    const auto [lo, hi] = project.clipLimits (drag.track, drag.clip);
    const double minLen = 0.02;
    if (drag.part == Hit::body)
        dragDelta = juce::jmax (t - dragAnchorSeconds, -c.start());
    else if (drag.part == Hit::left)
        dragDelta = juce::jlimit (lo, c.end() - minLen, t);
    else
        dragDelta = juce::jlimit (c.start() + minLen, hi, t);
    repaint (tracksArea);
}

void StudioView::mouseUp (const juce::MouseEvent& e)
{
    if (! dragging)
    {
        if (drag.part == Hit::body)
        {
            project.seek ((juce::int64) (xToTime ((float) e.getMouseDownX()) * engine.getSampleRate()));
            updateTransportButtons();
            repaint();
        }
        drag = {};
        return;
    }
    dragging = false;
    const auto d = drag;
    drag = {};
    const auto& c = project.session().tracks[(size_t) d.track].clips[(size_t) d.clip];
    if (d.part == Hit::body)
    {
        const double newStart = c.start() + dragDelta;
        if (project.moveClip (d.track, d.clip, newStart))
        {
            selectClipAt (d.track, juce::jmax (0.0, newStart));
            notify (utf8 ("Trecho movido para ") + formatTime (newStart) + utf8 (". Ctrl+Z desfaz."));
        }
    }
    else
    {
        const double a = d.part == Hit::left ? dragDelta : c.start(), b = d.part == Hit::right ? dragDelta : c.end();
        if (project.trimClip (d.track, d.clip, a, b))
            selectClipAt (d.track, a);
    }
    updateEditButtons();
    repaint();
}

void StudioView::mouseMove (const juce::MouseEvent& e)
{
    const auto h = hitTest (e.getPosition());
    setMouseCursor (h.part == Hit::left || h.part == Hit::right ? juce::MouseCursor::LeftRightResizeCursor
                    : h.part == Hit::body                       ? juce::MouseCursor::DraggingHandCursor
                                                                : juce::MouseCursor::NormalCursor);
}

void StudioView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! lanesArea().contains (e.getPosition()) && ! refArea.contains (e.getPosition()))
        return;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        setZoom (zoom * (w.deltaY > 0 ? 1.25 : 0.8), xToTime ((float) e.x));
        return;
    }
    if (zoom <= 1.0)
        return;
    const float delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
    viewStart -= (double) delta * visibleSeconds() * 0.5;
    updateScrollBar();
    repaint();
}

void StudioView::timerCallback()
{
    project.poll();
    checkTranspose();
    if (needsRefresh)
        refresh();
    const auto st = engine.getState();
    const double rate = engine.getSampleRate();
    timeLabel.setText (formatTime ((double) engine.getPosition() / rate), juce::dontSendNotification);
    updateTransportButtons();
    if (st != StudioEngine::State::stopped)
    {
        lastViewSeconds = viewSeconds(); // the view only grows while running
        // follow the playhead when zoomed in
        const double now = (double) engine.getPosition() / rate;
        if (zoom > 1.0 && (now > viewStart + visibleSeconds() * 0.95 || now < viewStart))
            viewStart = now - visibleSeconds() * 0.1;
        updateScrollBar();
        updateEditButtons();
        repaint (tracksArea.getUnion (refArea).expanded (2));
    }
}

} // namespace gsp::ui
