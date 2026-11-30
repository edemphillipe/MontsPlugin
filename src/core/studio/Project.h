#pragma once

// A recording project: a folder with session.json and the recorded takes.
//
//   <folder>/session.json         tracks, mixer, reference music, click
//   <folder>/Takes/*.wav          every take: the clean guitar (DI, mono) and the
//                                 processed sound (stereo), 24-bit WAV
//
// Takes are never overwritten or deleted by recording again or re-amping: a new take gets
// new files and the track points to them.
//
// All methods run on the UI thread.

#include "studio/StudioEngine.h"
#include "studio/Mastering.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace gsp::studio
{

// A clip: part of one recorded take, placed on the timeline.
//
// The take's files sit on the timeline as they were recorded (diStart / wetStart: where
// each file's first sample was). The clip uses the part [srcIn, srcOut) of that original
// placement, moved by `offset`. So it plays at [srcIn + offset, srcOut + offset), and the
// wet file sample for timeline time t is at (t - offset - wetStart).
struct Clip
{
    juce::String diFile, wetFile;          // relative to the project folder
    double diStart = 0.0, wetStart = 0.0;
    double srcIn = 0.0, srcOut = 0.0;
    double offset = 0.0;
    juce::var tone;                         // the sound it was recorded / re-amped with
    juce::String label;

    double start() const noexcept { return srcIn + offset; }
    double end() const noexcept { return srcOut + offset; }
    double length() const noexcept { return srcOut - srcIn; }
    bool operator== (const Clip& o) const
    {
        auto same = [] (double a, double b) { return std::abs (a - b) < 1.0e-9; };
        return diFile == o.diFile && wetFile == o.wetFile && same (diStart, o.diStart) && same (wetStart, o.wetStart)
               && same (srcIn, o.srcIn) && same (srcOut, o.srcOut) && same (offset, o.offset);
    }
};

// A saved version of a track (before a recording over it or a re-amp).
struct TrackVersion
{
    std::vector<Clip> clips;
    juce::var tone;
    juce::String label;
};

struct TrackInfo
{
    juce::String name;
    std::vector<Clip> clips;        // never overlapping, sorted by start
    juce::var tone;                 // sound of the latest recording / re-amp
    juce::String takeLabel;
    std::vector<TrackVersion> history; // earlier versions, newest last
    float volumeDb = 0.0f, pan = 0.0f;
    bool mute = false, solo = false;

    bool hasDi() const { for (const auto& c : clips) if (c.diFile.isNotEmpty()) return true; return false; }
    double end() const { double e = 0.0; for (const auto& c : clips) e = std::max (e, c.end()); return e; }
    TrackVersion version() const { return { clips, tone, takeLabel }; }
    void setVersion (const TrackVersion& v) { clips = v.clips; tone = v.tone; takeLabel = v.label; }
};

struct SessionInfo
{
    std::vector<TrackInfo> tracks;
    juce::String backingFile; // reference music (absolute path)
    int backingTranspose = 0;        // semitones
    juce::String backingTransposed;  // the transposed copy, relative to the project folder
    float backingVolumeDb = -6.0f;
    bool backingMute = false;
    bool clickOn = false;
    float clickVolumeDb = -12.0f;
    int nextTake = 1;

    juce::var toVar() const;
    static SessionInfo fromVar (const juce::var&);
};

class Project
{
public:
    // realtimePlayback: read ahead on a background thread (the app). Tests and the
    // mix export read the files directly.
    Project (StudioEngine& engine, bool realtimePlayback = true);
    ~Project();

    bool open (const juce::File& folder, juce::String& error); // creates it if needed
    void close();                                                     // stop and release every file
    bool rename (const juce::String& newName, juce::String& error);   // renames the folder, stays open
    bool moveToTrash (juce::String& error);                           // the whole folder goes to the trash
    bool isOpen() const { return folder != juce::File(); }
    const juce::File& getFolder() const { return folder; }
    SessionInfo& session() { return info; }
    void save();

    void pushMixer();                    // session mixer -> engine
    bool rebuild (juce::String& error);  // (re)load the audio files; transport must be stopped
    void setLatencySamples (int samples) { latency = juce::jmax (0, samples); }

    // transport
    void play();
    void stop();                         // also finishes a recording / re-amp
    void seek (juce::int64 position);
    bool record (int track, juce::String& error); // track -1 = new track
    bool reamp (int track, juce::String& error);
    void poll();                         // UI timer: finishes a re-amp that reached its end

    bool removeTrack (int track);

    // ---- editing (each one can be undone)
    bool splitClip (int track, double atSeconds);                            // cut the clip under that time in two
    bool deleteClip (int track, int clip);
    bool moveClip (int track, int clip, double newStartSeconds);             // the moved clip goes on top
    bool trimClip (int track, int clip, double newStartSeconds, double newEndSeconds);
    bool undo();
    bool redo();
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }
    // longest stretch the clip can cover (where its sound file has audio)
    std::pair<double, double> clipLimits (int track, int clip) const;
    // pre-roll for recording: playback starts this long before the punch-in point
    double preRollSeconds = 0.0;
    static constexpr double reampTailSeconds = 3.0;
    bool useTake (int track, int historyIndex); // make an earlier take the current one (the current goes to the history)
    // the sound in use right now, stored with every new take (set by the app)
    std::function<juce::var()> toneProvider;
    bool setBacking (const juce::File& file, juce::String& error);
    void clearBacking();
    // Key of the reference music. The transposed copy must already exist (renderTransposed
    // into transposedFileFor): this only switches to it. 0 = the original file.
    juce::File transposedFileFor (int semitones) const;
    bool setBackingTranspose (int semitones, juce::String& error);
    juce::File backingPlayFile() const; // what plays: the transposed copy, or the original

    juce::int64 lengthSamples() const;   // end of the last track (or of the reference music)
    // master: automatic mastering (see Mastering.h) before writing; nullptr = the plain mix
    bool exportMix (const juce::File& out, juce::String& error, float* peakOut = nullptr,
                    const MasterSettings* master = nullptr, MasterReport* masterReport = nullptr);

    juce::File fileFor (const juce::String& relative) const { return folder.getChildFile (relative); }
    juce::AudioFormatManager& getFormats() { return formats; }
    juce::String getLastNotice() const { return notice; }

    std::function<void()> onChanged; // takes or tracks changed (after stop/finish)

private:
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> makeWriter (const juce::File& f, int channels, juce::String& error);
    std::unique_ptr<FilePlayer> makePlayer (const juce::File& f, juce::int64 start, bool realtime, double rate, int block,
                                            juce::int64 windowBegin = -FilePlayer::unbounded, juce::int64 windowEnd = FilePlayer::unbounded);
    std::unique_ptr<StudioEngine::Graph> buildGraph (bool realtime, double rate, int block, int reampTrack, juce::String& error);
    void finish (StudioEngine::Finished f);
    void pushMixerTo (StudioEngine& e) const;
    juce::int64 graphLength = 0;
    juce::String newTakeName (const juce::String& suffix);

    StudioEngine& engine;
    bool realtime;
    juce::TimeSliceThread io { "Guitar Studio Pro disk" };
    juce::AudioFormatManager formats;
    juce::File folder;
    SessionInfo info;
    int latency = 0;
    juce::String pendingDi, pendingWet; // files of the take being recorded
    juce::var pendingTone;
    static juce::String takeLabelNow (const juce::String& kind);
    juce::String notice;

    void pushUndo();
    void afterEdit();
    double fileSeconds (const juce::String& relative) const; // length, 0 if unreadable
    void normaliseClips();                                    // fill in clip ends of old sessions
    static void placeOnTop (std::vector<Clip>& clips, const Clip& top);
    std::vector<std::vector<TrackInfo>> undoStack, redoStack;
};

} // namespace gsp::studio
