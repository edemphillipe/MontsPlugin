#pragma once

// The "GRAVAÇÃO" tab: transport, project, reference music and up to 8 tracks with
// waveforms and a small mixer per track (record-arm, mute, solo, volume, pan, re-amp).

#include "LookAndFeel.h"

#include "studio/Project.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <map>

namespace gsp::ui
{

class TrackHeader final : public juce::Component
{
public:
    TrackHeader();
    void paint (juce::Graphics&) override;
    void resized() override;

    juce::Label name;
    juce::TextButton arm { juce::String::fromUTF8 ("●") }, mute { "M" }, solo { "S" }, reamp { "Reamp" }, remove { "X" }, takes { "Takes" };
    juce::Slider volume, pan;
    bool selected = false;
};

class StudioView final : public juce::Component,
                         private juce::Timer,
                         private juce::ChangeListener,
                         private juce::ScrollBar::Listener,
                         public juce::FileDragAndDropTarget
{
public:
    StudioView (studio::StudioEngine&, studio::Project&, juce::PropertiesFile&);
    ~StudioView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    // drop an audio file anywhere on the tab: it becomes the reference music
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

    // editing keys (S, Delete, Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y, +, -); true if used
    bool editKey (const juce::KeyPress&);

    void openInitialProject();   // last project, or a new "Projeto 1"
    void refresh();              // tracks/takes changed
    bool togglePlay();           // space bar
    void startRecording();

    // returns an error text when there is no audio device / input to record from
    std::function<juce::String()> checkAudio;
    // puts a take's sound (pedalboard, amp, cabinet...) back on the board
    std::function<void (const juce::var&)> onLoadTone;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;

    // ---- editing
    struct Hit { int track = -1, clip = -1; enum Part { none, body, left, right } part = none; };
    Hit hitTest (juce::Point<int>) const;
    juce::AudioThumbnail* thumbFor (const juce::String& wetFile);
    void splitAtPlayhead();
    void deleteSelected();
    void doUndo (bool redo);
    void showClipMenu (int track, int clip, double atSeconds);
    void selectClipAt (int track, double startSeconds);
    void setZoom (double newZoom, double anchorSeconds);
    void updateScrollBar();
    void updateEditButtons();
    int editTrack() const;   // track for "cut at the playhead": selected clip's track, else armed
    // where a clip is drawn while it is being dragged
    std::pair<double, double> shownRange (int track, int clip) const;

    juce::File projectsRoot() const;
    void refreshProjectList();
    void openProject (const juce::File&);
    void newProject();
    void showProjectMenu();
    void renameProject();
    void deleteProject();
    void showTakesMenu (int track);
    void exportMix();
    void chooseReference();
    void updateTransportButtons();
    void notify (const juce::String& text, bool error = false);

    juce::Rectangle<int> lanesArea() const;  // waveform area of all lanes (with ruler on top)
    juce::Rectangle<int> laneRect (int i) const;
    double viewSeconds() const;    // whole timeline (scroll range)
    double visibleSeconds() const; // shown at this zoom
    float timeToX (double seconds) const;
    double xToTime (float x) const;

    studio::StudioEngine& engine;
    studio::Project& project;
    juce::PropertiesFile& settings;

    // top bar
    juce::ComboBox projectSelect;
    juce::TextButton newProjectButton { "Novo projeto" }, projectMenuButton { juce::String::fromUTF8 ("Projeto ▾") };
    juce::TextButton toStartButton { "|<" }, playButton { "Tocar" }, stopButton { "Parar" }, recordButton { "Gravar" };
    juce::Label timeLabel;
    juce::ToggleButton clickToggle { juce::String::fromUTF8 ("Metrônomo") };
    juce::Slider clickVolume;
    juce::TextButton exportButton { "Exportar mix" };
    juce::ToggleButton masterToggle { "Masterizar" };
public:
    juce::TextButton latencyButton { juce::String::fromUTF8 ("Latência...") };
    std::function<void()> onLatency;
private:

    // reference music
    juce::TextButton refButton { juce::String::fromUTF8 ("Música de referência...") }, refRemove { "Remover" };
    juce::Label refName;
    juce::Slider refVolume;
    juce::ToggleButton refMute { "Mudo" };
    juce::ComboBox refKey;
    struct TransposeJob;
    std::unique_ptr<TransposeJob> transposeJob;
    void startTranspose (int semitones);
    void checkTranspose();

    juce::OwnedArray<TrackHeader> headers;
    juce::AudioThumbnailCache thumbCache { 32 };
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbs; // one per sound file
    std::unique_ptr<juce::AudioThumbnail> refThumb;
    juce::Label noticeLabel;
    std::unique_ptr<juce::FileChooser> chooser;

    // edit bar
    juce::TextButton splitButton { "Cortar (S)" }, deleteButton { "Apagar trecho" }, undoButton { "Desfazer" }, redoButton { "Refazer" };
    juce::Label preRollLabel { {}, juce::String::fromUTF8 ("Pré-roll") };
    juce::ComboBox preRollBox;
    juce::TextButton zoomOut { "-" }, zoomIn { "+" }, zoomFit { "Tudo" };
    juce::Label editHint;
    juce::ScrollBar hScroll { false };
    juce::Rectangle<int> editBar;

    int selTrack = -1, selClip = -1;
    Hit drag;
    bool dragging = false;
    bool dropHover = false;
    double dragAnchorSeconds = 0.0, dragDelta = 0.0;  // move: offset, trims: new edge time
    double zoom = 1.0, viewStart = 0.0;

    int armed = -1;          // track to record over (-1: a new track)
    bool needsRefresh = false;
    int reampingTrack = -1;
    double takeStartSeconds = 0.0;
    juce::Rectangle<int> refArea, tracksArea;
    int laneHeight = 52;
    double lastViewSeconds = 30.0;

    static constexpr int headerWidth = 300, rulerHeight = 18, refHeight = 52;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioView)
};

} // namespace gsp::ui
