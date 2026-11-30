#include "studio/Project.h"

#include <cmath>

namespace gsp::studio
{

// ================================================================ SessionInfo
namespace
{
juce::var clipToVar (const Clip& c)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("di", c.diFile);
    o->setProperty ("wet", c.wetFile);
    o->setProperty ("diStart", c.diStart);
    o->setProperty ("wetStart", c.wetStart);
    o->setProperty ("in", c.srcIn);
    o->setProperty ("out", c.srcOut);
    o->setProperty ("offset", c.offset);
    o->setProperty ("tone", c.tone);
    o->setProperty ("label", c.label);
    return juce::var (o);
}

Clip clipFromVar (const juce::var& v)
{
    Clip c;
    c.diFile = v.getProperty ("di", {}).toString();
    c.wetFile = v.getProperty ("wet", {}).toString();
    c.diStart = (double) v.getProperty ("diStart", 0.0);
    c.wetStart = (double) v.getProperty ("wetStart", c.diStart);
    c.srcIn = (double) v.getProperty ("in", c.wetStart);
    c.srcOut = (double) v.getProperty ("out", -1.0);
    c.offset = (double) v.getProperty ("offset", 0.0);
    c.tone = v.getProperty ("tone", {});
    c.label = v.getProperty ("label", {}).toString();
    return c;
}

juce::var clipsToVar (const std::vector<Clip>& clips)
{
    juce::Array<juce::var> list;
    for (const auto& c : clips)
        list.add (clipToVar (c));
    return list;
}

// version 1 sessions: one file pair per track / per history entry. The clip end is
// filled in by Project::normaliseClips() (it needs the file length).
std::vector<Clip> clipsFromVar (const juce::var& o, const juce::var& tone, const juce::String& label)
{
    std::vector<Clip> clips;
    if (auto* list = o.getProperty ("clips", {}).getArray())
    {
        for (const auto& c : *list)
            clips.push_back (clipFromVar (c));
        return clips;
    }
    const auto wet = o.getProperty ("wet", {}).toString();
    if (wet.isEmpty())
        return clips;
    Clip c;
    c.diFile = o.getProperty ("di", {}).toString();
    c.wetFile = wet;
    c.diStart = (double) o.getProperty ("diStart", 0.0);
    c.wetStart = (double) o.getProperty ("wetStart", c.diStart);
    c.srcIn = c.wetStart;
    c.srcOut = -1.0;
    c.tone = tone;
    c.label = label;
    clips.push_back (c);
    return clips;
}
} // namespace

juce::var SessionInfo::toVar() const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "guitar-studio-pro-session");
    root->setProperty ("version", 2);
    root->setProperty ("nextTake", nextTake);
    juce::Array<juce::var> list;
    for (const auto& t : tracks)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", t.name);
        o->setProperty ("clips", clipsToVar (t.clips));
        o->setProperty ("volume", t.volumeDb);
        o->setProperty ("pan", t.pan);
        o->setProperty ("mute", t.mute);
        o->setProperty ("solo", t.solo);
        o->setProperty ("tone", t.tone);
        o->setProperty ("label", t.takeLabel);
        juce::Array<juce::var> hist;
        for (const auto& h : t.history)
        {
            auto* ho = new juce::DynamicObject();
            ho->setProperty ("clips", clipsToVar (h.clips));
            ho->setProperty ("tone", h.tone);
            ho->setProperty ("label", h.label);
            hist.add (juce::var (ho));
        }
        o->setProperty ("history", hist);
        list.add (juce::var (o));
    }
    root->setProperty ("tracks", list);
    auto* backing = new juce::DynamicObject();
    backing->setProperty ("file", backingFile);
    backing->setProperty ("volume", backingVolumeDb);
    backing->setProperty ("mute", backingMute);
    backing->setProperty ("transpose", backingTranspose);
    backing->setProperty ("transposedFile", backingTransposed);
    root->setProperty ("reference", juce::var (backing));
    auto* click = new juce::DynamicObject();
    click->setProperty ("on", clickOn);
    click->setProperty ("volume", clickVolumeDb);
    root->setProperty ("click", juce::var (click));
    return juce::var (root);
}

SessionInfo SessionInfo::fromVar (const juce::var& v)
{
    SessionInfo s;
    s.nextTake = juce::jmax (1, (int) v.getProperty ("nextTake", 1));
    if (auto* list = v.getProperty ("tracks", {}).getArray())
        for (const auto& o : *list)
        {
            if (s.tracks.size() >= (size_t) maxTracks)
                break;
            TrackInfo t;
            t.name = o.getProperty ("name", "Faixa").toString();
            t.volumeDb = juce::jlimit (-80.0f, 12.0f, (float) (double) o.getProperty ("volume", 0.0));
            t.pan = juce::jlimit (-1.0f, 1.0f, (float) (double) o.getProperty ("pan", 0.0));
            t.mute = (bool) o.getProperty ("mute", false);
            t.solo = (bool) o.getProperty ("solo", false);
            t.tone = o.getProperty ("tone", {});
            t.takeLabel = o.getProperty ("label", {}).toString();
            t.clips = clipsFromVar (o, t.tone, t.takeLabel);
            if (auto* hist = o.getProperty ("history", {}).getArray())
                for (const auto& h : *hist)
                {
                    TrackVersion k;
                    k.tone = h.getProperty ("tone", {});
                    k.label = h.getProperty ("label", {}).toString();
                    k.clips = clipsFromVar (h, k.tone, k.label);
                    t.history.push_back (k);
                }
            s.tracks.push_back (t);
        }
    const auto backing = v.getProperty ("reference", {});
    s.backingFile = backing.getProperty ("file", {}).toString();
    s.backingVolumeDb = juce::jlimit (-80.0f, 12.0f, (float) (double) backing.getProperty ("volume", -6.0));
    s.backingMute = (bool) backing.getProperty ("mute", false);
    s.backingTranspose = juce::jlimit (-12, 12, (int) backing.getProperty ("transpose", 0));
    s.backingTransposed = backing.getProperty ("transposedFile", {}).toString();
    const auto click = v.getProperty ("click", {});
    s.clickOn = (bool) click.getProperty ("on", false);
    s.clickVolumeDb = juce::jlimit (-60.0f, 6.0f, (float) (double) click.getProperty ("volume", -12.0));
    return s;
}

// ================================================================ Project
Project::Project (StudioEngine& e, bool realtimePlayback) : engine (e), realtime (realtimePlayback)
{
    formats.registerBasicFormats();
    io.startThread();
}

Project::~Project()
{
    stop();
    engine.setGraph (nullptr);
    io.stopThread (2000);
}

void Project::close()
{
    stop();
    engine.setGraph (nullptr);
    engine.seek (0);
    graphLength = 0;
    folder = juce::File();
    info = SessionInfo();
}

bool Project::rename (const juce::String& newName, juce::String& error)
{
    if (! isOpen())
        return false;
    const auto legal = juce::File::createLegalFileName (newName.trim());
    if (legal.isEmpty())
    {
        error = juce::String::fromUTF8 ("Nome inválido.");
        return false;
    }
    const auto old = folder;
    const auto target = old.getSiblingFile (legal);
    if (target == old)
        return true;
    if (target.exists())
    {
        error = juce::String::fromUTF8 ("Já existe um projeto chamado \"") + legal + "\".";
        return false;
    }
    // reference music kept inside the project folder moves with it
    const juce::File backing (info.backingFile);
    const auto backingInside = info.backingFile.isNotEmpty() && backing.isAChildOf (old);
    const auto backingRelative = backing.getRelativePathFrom (old);
    close(); // the audio files must be closed before the folder can move (Windows)
    const bool moved = old.moveFileTo (target);
    if (! moved)
        error = juce::String::fromUTF8 ("Não foi possível renomear a pasta do projeto.");
    juce::String openErr;
    if (! open (moved ? target : old, openErr) && error.isEmpty())
        error = openErr;
    if (moved && backingInside)
    {
        info.backingFile = target.getChildFile (backingRelative).getFullPathName();
        save();
        juce::String e;
        if (rebuild (e))
            notice.clear(); // the "file not found" from opening was only the old path
    }
    return moved;
}

bool Project::moveToTrash (juce::String& error)
{
    if (! isOpen())
        return false;
    const auto old = folder;
    close();
    if (! old.moveToTrash())
    {
        error = juce::String::fromUTF8 ("Não foi possível mover o projeto para a lixeira.");
        juce::String e;
        open (old, e);
        return false;
    }
    return true;
}

bool Project::open (const juce::File& dir, juce::String& error)
{
    stop();
    if (! dir.createDirectory() || ! dir.getChildFile ("Takes").createDirectory())
    {
        error = juce::String::fromUTF8 ("Não foi possível criar a pasta do projeto: ") + dir.getFullPathName();
        return false;
    }
    SessionInfo loaded;
    const auto json = dir.getChildFile ("session.json");
    if (json.existsAsFile())
    {
        const auto v = juce::JSON::parse (json);
        if (v.getProperty ("format", {}).toString() != "guitar-studio-pro-session")
        {
            error = juce::String::fromUTF8 ("O arquivo session.json deste projeto não é válido.");
            return false;
        }
        loaded = SessionInfo::fromVar (v);
    }
    folder = dir;
    info = loaded;
    undoStack.clear();
    redoStack.clear();
    normaliseClips();
    pushMixer();
    juce::String warn;
    rebuild (warn);
    engine.seek (0);
    notice = warn;
    return true;
}

void Project::save()
{
    if (isOpen())
        folder.getChildFile ("session.json").replaceWithText (juce::JSON::toString (info.toVar()));
}

void Project::pushMixerTo (StudioEngine& e) const
{
    for (int i = 0; i < maxTracks; ++i)
    {
        auto& p = e.trackParams[(size_t) i];
        if (i < (int) info.tracks.size())
        {
            const auto& t = info.tracks[(size_t) i];
            p.volumeDb = t.volumeDb;
            p.pan = t.pan;
            p.mute = t.mute;
            p.solo = t.solo;
        }
        else
        {
            p.volumeDb = 0.0f;
            p.pan = 0.0f;
            p.mute = false;
            p.solo = false;
        }
    }
    e.backingVolumeDb = info.backingVolumeDb;
    e.backingMute = info.backingMute;
    e.clickVolumeDb = info.clickVolumeDb;
}

void Project::pushMixer()
{
    pushMixerTo (engine);
    engine.clickOn = info.clickOn;
}

std::unique_ptr<FilePlayer> Project::makePlayer (const juce::File& f, juce::int64 start, bool rt, double rate, int block,
                                                 juce::int64 windowBegin, juce::int64 windowEnd)
{
    if (! f.existsAsFile())
        return nullptr;
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr || reader->lengthInSamples <= 0)
        return nullptr;
    return std::make_unique<FilePlayer> (std::move (reader), rate, block, rt ? &io : nullptr, start, windowBegin, windowEnd);
}

double Project::fileSeconds (const juce::String& relative) const
{
    std::unique_ptr<juce::AudioFormatReader> r (const_cast<juce::AudioFormatManager&> (formats).createReaderFor (fileFor (relative)));
    return r != nullptr && r->sampleRate > 0.0 ? (double) r->lengthInSamples / r->sampleRate : 0.0;
}

void Project::normaliseClips()
{
    auto fix = [this] (std::vector<Clip>& clips)
    {
        for (auto& c : clips)
            if (c.srcOut < c.srcIn)
                c.srcOut = c.wetStart + fileSeconds (c.wetFile);
        clips.erase (std::remove_if (clips.begin(), clips.end(), [] (const Clip& c) { return c.length() <= 0.0; }), clips.end());
        std::sort (clips.begin(), clips.end(), [] (const Clip& a, const Clip& b) { return a.start() < b.start(); });
    };
    for (auto& t : info.tracks)
    {
        fix (t.clips);
        for (auto& h : t.history)
            fix (h.clips);
    }
}

std::unique_ptr<StudioEngine::Graph> Project::buildGraph (bool rt, double rate, int block, int reampTrack, juce::String& error)
{
    auto g = std::make_unique<StudioEngine::Graph>();
    juce::StringArray missing;
    auto samples = [rate] (double seconds) { return (juce::int64) std::llround (seconds * rate); };
    for (size_t i = 0; i < info.tracks.size() && i < (size_t) maxTracks; ++i)
    {
        const auto& t = info.tracks[i];
        bool bad = false;
        for (const auto& c : t.clips)
        {
            auto p = makePlayer (fileFor (c.wetFile), samples (c.wetStart + c.offset), rt, rate, block, samples (c.start()), samples (c.end()));
            if (p != nullptr)
                g->tracks[i].push_back (std::move (p));
            else
                bad = true;
        }
        if (bad)
            missing.add (t.name);
    }
    if (info.backingFile.isNotEmpty())
    {
        g->backing = makePlayer (backingPlayFile(), 0, rt, rate, block);
        if (g->backing == nullptr)
            missing.add (juce::String::fromUTF8 ("música de referência"));
    }
    if (reampTrack >= 0 && reampTrack < (int) info.tracks.size())
    {
        const auto& t = info.tracks[(size_t) reampTrack];
        for (const auto& c : t.clips)
            if (c.diFile.isNotEmpty())
                if (auto p = makePlayer (fileFor (c.diFile), samples (c.diStart + c.offset), rt, rate, block, samples (c.start()), samples (c.end())))
                    g->reampSources.push_back (std::move (p));
    }
    if (! missing.isEmpty())
        error = juce::String::fromUTF8 ("Arquivo não encontrado ou ilegível: ") + missing.joinIntoString (", ");
    return g;
}

namespace
{
juce::int64 lengthOf (const StudioEngine::Graph& g)
{
    juce::int64 len = 0;
    for (const auto& t : g.tracks)
        for (const auto& c : t)
            len = juce::jmax (len, c->getEnd());
    if (len == 0 && g.backing != nullptr)
        len = g.backing->getEnd();
    return len;
}
} // namespace

bool Project::rebuild (juce::String& error)
{
    if (engine.getState() != StudioEngine::State::stopped)
        stop();
    auto g = buildGraph (realtime, engine.getSampleRate(), engine.getMaxBlock(), -1, error);
    graphLength = lengthOf (*g);
    engine.setGraph (std::move (g));
    engine.seek (engine.getPosition());
    return error.isEmpty();
}

juce::int64 Project::lengthSamples() const { return graphLength; }

juce::String Project::newTakeName (const juce::String& suffix)
{
    return "Takes/Take" + juce::String (info.nextTake).paddedLeft ('0', 3) + "_" + suffix + ".wav";
}

std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> Project::makeWriter (const juce::File& f, int channels, juce::String& error)
{
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (f);
    if (static_cast<juce::FileOutputStream*> (stream.get())->failedToOpen())
    {
        error = juce::String::fromUTF8 ("Não foi possível criar o arquivo ") + f.getFullPathName();
        return nullptr;
    }
    juce::WavAudioFormat wav;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (engine.getSampleRate())
                             .withNumChannels (channels)
                             .withBitsPerSample (24);
    auto writer = wav.createWriterFor (stream, options);
    if (writer == nullptr)
    {
        error = juce::String::fromUTF8 ("Não foi possível gravar WAV em ") + f.getFullPathName();
        return nullptr;
    }
    return std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), io,
                                                                       (int) juce::jmax (65536.0, engine.getSampleRate() * 4.0));
}

void Project::play()
{
    if (engine.getState() == StudioEngine::State::stopped)
        engine.play();
}

void Project::seek (juce::int64 pos)
{
    if (engine.getState() != StudioEngine::State::stopped)
        stop();
    engine.seek (pos);
}

bool Project::record (int track, juce::String& error)
{
    if (! isOpen())
    {
        error = "Abra ou crie um projeto antes de gravar.";
        return false;
    }
    if (engine.getState() != StudioEngine::State::stopped)
        stop();
    if (track >= (int) info.tracks.size())
        track = -1;
    if (track < 0 && (int) info.tracks.size() >= maxTracks)
    {
        error = juce::String::fromUTF8 ("O projeto já tem ") + juce::String (maxTracks) + " faixas. Escolha uma faixa para gravar por cima ou apague uma.";
        return false;
    }
    pendingDi = newTakeName ("DI");
    pendingWet = newTakeName ("som");
    auto di = makeWriter (fileFor (pendingDi), 1, error);
    auto wet = di != nullptr ? makeWriter (fileFor (pendingWet), 2, error) : nullptr;
    if (di == nullptr || wet == nullptr)
        return false;
    ++info.nextTake;
    pendingTone = toneProvider ? toneProvider() : juce::var();
    save();
    // pre-roll: play a little before the punch-in point so you can come in on time
    const auto punch = engine.getPosition();
    const auto preRoll = (juce::int64) std::llround (juce::jmax (0.0, preRollSeconds) * engine.getSampleRate());
    if (preRoll > 0)
        engine.seek (juce::jmax ((juce::int64) 0, punch - preRoll));
    engine.record (std::move (di), std::move (wet), track, punch);
    return true;
}

bool Project::reamp (int track, juce::String& error)
{
    if (! isOpen() || track < 0 || track >= (int) info.tracks.size())
    {
        error = "Escolha uma faixa para o reamp.";
        return false;
    }
    if (engine.getState() != StudioEngine::State::stopped)
        stop();
    const auto& t = info.tracks[(size_t) track];
    if (! t.hasDi())
    {
        error = juce::String::fromUTF8 ("Esta faixa não tem a gravação limpa (DI), então não dá para fazer reamp.");
        return false;
    }
    auto g = buildGraph (realtime, engine.getSampleRate(), engine.getMaxBlock(), track, error);
    if (g->reampSources.empty())
    {
        error = juce::String::fromUTF8 ("Não foi possível ler a gravação limpa (DI) desta faixa.");
        return false;
    }
    error.clear(); // a missing file on another track does not stop a re-amp
    juce::int64 from = std::numeric_limits<juce::int64>::max(), last = 0;
    for (const auto& c : g->reampSources)
    {
        from = juce::jmin (from, c->getStart());
        last = juce::jmax (last, c->getEnd());
    }
    from = juce::jmax ((juce::int64) 0, from);
    // keep playing a little after the DI ends so delay and reverb tails are recorded
    const auto end = last + (juce::int64) (engine.getSampleRate() * reampTailSeconds);
    graphLength = lengthOf (*g);
    engine.setGraph (std::move (g));
    engine.seek (from);

    pendingWet = newTakeName ("reamp");
    pendingDi.clear();
    auto wet = makeWriter (fileFor (pendingWet), 2, error);
    if (wet == nullptr)
    {
        juce::String ignored;
        rebuild (ignored);
        return false;
    }
    ++info.nextTake;
    pendingTone = toneProvider ? toneProvider() : juce::var();
    save();
    engine.reamp (std::move (wet), track, end);
    return true;
}

void Project::poll()
{
    if (engine.reachedEnd() && engine.getState() == StudioEngine::State::stopped)
        finish (engine.stop());
}

void Project::stop()
{
    finish (engine.stop());
}

void Project::finish (StudioEngine::Finished f)
{
    const bool wasTake = f.was == StudioEngine::State::recording || f.was == StudioEngine::State::reamping;
    const auto dropped = engine.droppedSamples();
    f.di.reset();  // flushes and closes the files
    f.wet.reset();
    if (! wasTake)
        return;

    const double rate = engine.getSampleRate();
    const auto recorded = f.endPosition - f.startPosition;
    if (f.was == StudioEngine::State::reamping && ! engine.reachedEnd())
    {
        // stopped before the end: keep the track's previous sound
        fileFor (pendingWet).deleteFile();
        notice = "Reamp cancelado. A faixa continua com o som anterior.";
    }
    else if (recorded <= 0)
    {
        fileFor (pendingWet).deleteFile();
        if (pendingDi.isNotEmpty())
            fileFor (pendingDi).deleteFile();
        notice = "Nada foi gravado.";
    }
    else if (f.was == StudioEngine::State::recording)
    {
        // what was played at timeline position p reaches the input `latency` samples later
        const double start = (double) (f.startPosition - latency) / rate;
        Clip clip;
        clip.diFile = pendingDi;
        clip.wetFile = pendingWet;
        clip.diStart = clip.wetStart = clip.srcIn = start;
        clip.srcOut = start + (double) recorded / rate;
        clip.tone = pendingTone;
        clip.label = takeLabelNow (juce::String::fromUTF8 ("Gravação"));
        pushUndo();
        if (f.track >= 0 && f.track < (int) info.tracks.size())
        {
            // punch-in: only the recorded stretch is replaced; the version before stays in Takes
            auto& t = info.tracks[(size_t) f.track];
            if (! t.clips.empty())
                t.history.push_back (t.version());
            placeOnTop (t.clips, clip);
            t.tone = clip.tone;
            t.takeLabel = clip.label;
        }
        else
        {
            TrackInfo t;
            t.name = "Faixa " + juce::String ((int) info.tracks.size() + 1);
            t.clips.push_back (clip);
            t.tone = clip.tone;
            t.takeLabel = clip.label;
            info.tracks.push_back (t);
        }
        notice = "Gravado: " + juce::String ((double) recorded / rate, 1) + " s.";
    }
    else if (f.track >= 0 && f.track < (int) info.tracks.size())
    {
        pushUndo();
        auto& t = info.tracks[(size_t) f.track];
        t.history.push_back (t.version()); // the sound before the re-amp stays available
        // every clip now plays the re-amped file, which is aligned with the timeline;
        // clips are stretched over their delay / reverb tail where there is room
        const double reampStart = (double) f.startPosition / rate;
        const auto label = takeLabelNow ("Reamp");
        for (size_t k = 0; k < t.clips.size(); ++k)
        {
            auto& c = t.clips[k];
            const double nextStart = k + 1 < t.clips.size() ? t.clips[k + 1].start() : c.end() + reampTailSeconds;
            c.srcOut += juce::jmax (0.0, juce::jmin (reampTailSeconds, nextStart - c.end()));
            c.wetFile = pendingWet;
            c.wetStart = reampStart - c.offset;
            c.tone = pendingTone;
            c.label = label;
        }
        t.tone = pendingTone;
        t.takeLabel = label;
        notice = juce::String::fromUTF8 ("Reamp concluído na ") + t.name + ".";
    }
    if (dropped > 0)
        notice << juce::String::fromUTF8 (" Atenção: ") << juce::String ((double) dropped / rate, 2)
               << juce::String::fromUTF8 (" s não couberam no disco a tempo (disco lento?).");

    pendingDi.clear();
    pendingWet.clear();
    save();
    pushMixer();
    juce::String err;
    rebuild (err);
    if (f.was == StudioEngine::State::reamping)
        engine.seek (f.startPosition);
    if (onChanged)
        onChanged();
}

juce::String Project::takeLabelNow (const juce::String& kind)
{
    return kind + " " + juce::Time::getCurrentTime().formatted ("%d/%m %H:%M");
}

bool Project::useTake (int track, int historyIndex)
{
    if (track < 0 || track >= (int) info.tracks.size())
        return false;
    auto& t = info.tracks[(size_t) track];
    if (historyIndex < 0 || historyIndex >= (int) t.history.size())
        return false;
    stop();
    pushUndo();
    const auto chosen = t.history[(size_t) historyIndex];
    t.history.erase (t.history.begin() + historyIndex);
    t.history.push_back (t.version());
    t.setVersion (chosen);
    save();
    juce::String err;
    rebuild (err);
    if (onChanged)
        onChanged();
    return true;
}

// ---------------------------------------------------------------- editing
void Project::pushUndo()
{
    undoStack.push_back (info.tracks);
    if (undoStack.size() > 100)
        undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void Project::afterEdit()
{
    save();
    pushMixer();
    juce::String err;
    rebuild (err);
    if (onChanged)
        onChanged();
}

bool Project::undo()
{
    if (undoStack.empty())
        return false;
    stop();
    redoStack.push_back (info.tracks);
    info.tracks = undoStack.back();
    undoStack.pop_back();
    afterEdit();
    return true;
}

bool Project::redo()
{
    if (redoStack.empty())
        return false;
    stop();
    undoStack.push_back (info.tracks);
    info.tracks = redoStack.back();
    redoStack.pop_back();
    afterEdit();
    return true;
}

void Project::placeOnTop (std::vector<Clip>& clips, const Clip& top)
{
    // whatever was under the new clip is cut away (split in two if it covered both sides)
    std::vector<Clip> result;
    for (const auto& c : clips)
    {
        if (c.end() <= top.start() || c.start() >= top.end())
        {
            result.push_back (c);
            continue;
        }
        if (c.start() < top.start())
        {
            auto left = c;
            left.srcOut = top.start() - c.offset;
            result.push_back (left);
        }
        if (c.end() > top.end())
        {
            auto right = c;
            right.srcIn = top.end() - c.offset;
            result.push_back (right);
        }
    }
    result.push_back (top);
    result.erase (std::remove_if (result.begin(), result.end(), [] (const Clip& c) { return c.length() < 1.0e-4; }), result.end());
    std::sort (result.begin(), result.end(), [] (const Clip& a, const Clip& b) { return a.start() < b.start(); });
    clips = std::move (result);
}

std::pair<double, double> Project::clipLimits (int track, int clip) const
{
    if (track < 0 || track >= (int) info.tracks.size() || clip < 0 || clip >= (int) info.tracks[(size_t) track].clips.size())
        return { 0.0, 0.0 };
    const auto& c = info.tracks[(size_t) track].clips[(size_t) clip];
    const double lo = c.wetStart + c.offset, hi = lo + fileSeconds (c.wetFile);
    return { juce::jmax (0.0, lo), hi };
}

bool Project::splitClip (int track, double at)
{
    if (track < 0 || track >= (int) info.tracks.size())
        return false;
    auto& clips = info.tracks[(size_t) track].clips;
    for (size_t k = 0; k < clips.size(); ++k)
    {
        const auto& c = clips[k];
        if (at <= c.start() + 0.005 || at >= c.end() - 0.005)
            continue;
        stop();
        pushUndo();
        auto left = clips[k], right = clips[k];
        left.srcOut = at - left.offset;
        right.srcIn = at - right.offset;
        clips[k] = left;
        clips.insert (clips.begin() + (long) k + 1, right);
        afterEdit();
        return true;
    }
    return false;
}

bool Project::deleteClip (int track, int clip)
{
    if (track < 0 || track >= (int) info.tracks.size() || clip < 0 || clip >= (int) info.tracks[(size_t) track].clips.size())
        return false;
    stop();
    pushUndo();
    auto& clips = info.tracks[(size_t) track].clips;
    clips.erase (clips.begin() + clip); // the audio files stay in Takes
    afterEdit();
    return true;
}

bool Project::moveClip (int track, int clip, double newStart)
{
    if (track < 0 || track >= (int) info.tracks.size() || clip < 0 || clip >= (int) info.tracks[(size_t) track].clips.size())
        return false;
    auto& clips = info.tracks[(size_t) track].clips;
    auto moved = clips[(size_t) clip];
    newStart = juce::jmax (0.0, newStart);
    if (std::abs (newStart - moved.start()) < 1.0e-6)
        return false;
    stop();
    pushUndo();
    moved.offset += newStart - moved.start();
    clips.erase (clips.begin() + clip);
    placeOnTop (clips, moved);
    afterEdit();
    return true;
}

bool Project::trimClip (int track, int clip, double newStart, double newEnd)
{
    if (track < 0 || track >= (int) info.tracks.size() || clip < 0 || clip >= (int) info.tracks[(size_t) track].clips.size())
        return false;
    const auto [lo, hi] = clipLimits (track, clip);
    newStart = juce::jlimit (lo, hi, newStart);
    newEnd = juce::jlimit (lo, hi, newEnd);
    if (newEnd - newStart < 0.01)
        return false;
    auto& clips = info.tracks[(size_t) track].clips;
    auto c = clips[(size_t) clip];
    if (std::abs (newStart - c.start()) < 1.0e-6 && std::abs (newEnd - c.end()) < 1.0e-6)
        return false;
    stop();
    pushUndo();
    c.srcIn = newStart - c.offset;
    c.srcOut = newEnd - c.offset;
    clips.erase (clips.begin() + clip);
    placeOnTop (clips, c); // growing over a neighbour covers it
    afterEdit();
    return true;
}

bool Project::removeTrack (int track)
{
    if (track < 0 || track >= (int) info.tracks.size())
        return false;
    stop();
    pushUndo();
    info.tracks.erase (info.tracks.begin() + track); // the takes stay on disk
    save();
    pushMixer();
    juce::String err;
    rebuild (err);
    if (onChanged)
        onChanged();
    return true;
}

bool Project::setBacking (const juce::File& file, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = juce::String::fromUTF8 ("Formato de áudio não suportado: ") + file.getFileName();
        return false;
    }
    stop();
    info.backingFile = file.getFullPathName();
    info.backingTranspose = 0;
    info.backingTransposed.clear();
    save();
    pushMixer();
    rebuild (error);
    if (onChanged)
        onChanged();
    return error.isEmpty();
}

void Project::clearBacking()
{
    stop();
    info.backingFile.clear();
    info.backingTranspose = 0;
    info.backingTransposed.clear();
    save();
    juce::String err;
    rebuild (err);
    if (onChanged)
        onChanged();
}

juce::File Project::transposedFileFor (int st) const
{
    const auto name = juce::File (info.backingFile).getFileNameWithoutExtension();
    return folder.getChildFile (juce::String::fromUTF8 ("Referência"))
        .getChildFile (juce::File::createLegalFileName (name + " (" + (st > 0 ? "+" : "") + juce::String (st) + ").wav"));
}

juce::File Project::backingPlayFile() const
{
    if (info.backingTranspose != 0 && info.backingTransposed.isNotEmpty())
        if (const auto f = fileFor (info.backingTransposed); f.existsAsFile())
            return f;
    return juce::File (info.backingFile);
}

bool Project::setBackingTranspose (int st, juce::String& error)
{
    if (! isOpen() || info.backingFile.isEmpty())
    {
        error = juce::String::fromUTF8 ("Carregue uma música de referência primeiro.");
        return false;
    }
    st = juce::jlimit (-12, 12, st);
    const auto f = transposedFileFor (st);
    if (st != 0 && ! f.existsAsFile())
    {
        error = juce::String::fromUTF8 ("A versão com o tom novo ainda não foi gerada.");
        return false;
    }
    stop();
    info.backingTranspose = st;
    info.backingTransposed = st != 0 ? f.getRelativePathFrom (folder).replaceCharacter ('\\', '/') : juce::String();
    save();
    juce::String err;
    const bool ok = rebuild (err);
    if (! ok)
        error = err;
    if (onChanged)
        onChanged();
    return ok;
}

bool Project::exportMix (const juce::File& out, juce::String& error, float* peakOut, const MasterSettings* master, MasterReport* masterReport)
{
    const double rate = engine.getSampleRate();
    constexpr int block = 4096;
    StudioEngine offline;
    offline.prepare (rate, block);
    auto g = buildGraph (false, rate, block, -1, error);
    const auto total = lengthOf (*g);
    if (total <= 0)
    {
        error = juce::String::fromUTF8 ("Não há nada gravado para exportar.");
        return false;
    }
    error.clear();
    offline.setGraph (std::move (g));
    pushMixerTo (offline);
    offline.clickOn = false;
    offline.seek (0);
    offline.play();

    out.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (out);
    if (static_cast<juce::FileOutputStream*> (stream.get())->failedToOpen())
    {
        error = juce::String::fromUTF8 ("Não foi possível criar ") + out.getFullPathName();
        return false;
    }
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr)
    {
        error = juce::String::fromUTF8 ("Não foi possível gravar WAV em ") + out.getFullPathName();
        return false;
    }

    struct Silent final : StudioEngine::Chain
    {
        void run (const float*, float* l, float* r, int n) noexcept override
        {
            juce::FloatVectorOperations::clear (l, n);
            juce::FloatVectorOperations::clear (r, n);
        }
    } silent;

    // the whole mix in memory (a 5 minute song is about 110 MB), so the mastering can look at all of it
    juce::AudioBuffer<float> mix (2, (int) total);
    std::vector<float> zeros ((size_t) block, 0.0f);
    for (juce::int64 done = 0; done < total;)
    {
        const int n = (int) juce::jmin ((juce::int64) block, total - done);
        offline.process (zeros.data(), mix.getWritePointer (0, (int) done), mix.getWritePointer (1, (int) done), n, silent);
        done += n;
    }
    if (master != nullptr)
    {
        MasterReport r;
        masterMix (mix, rate, *master, r);
        if (masterReport != nullptr)
            *masterReport = r;
    }
    if (peakOut != nullptr)
        *peakOut = mix.getMagnitude (0, mix.getNumSamples());
    if (! writer->writeFromAudioSampleBuffer (mix, 0, mix.getNumSamples()))
    {
        error = "Erro ao escrever " + out.getFullPathName();
        return false;
    }
    return true;
}

} // namespace gsp::studio
