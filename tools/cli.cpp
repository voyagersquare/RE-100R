// Command line renderer / test harness for the RE-100R DSP core.
//
//   re100r-cli render <in> <out.wav> [--engine pro|transient|classic|fast] [--speed 1.25]
//              [--pitch st] [--formant st] [--preserve] [--marker src:warped]... [--realtime]
//   re100r-cli analyse <in>
//   re100r-cli synctest [--engine ...]      (warps a click track and measures timing error)

#include "dsp/OfflineRenderer.h"
#include "dsp/Analysis.h"
#include "audio/AudioEngine.h"
#include "dsp/Batch.h"
#include "Project.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

using namespace re100r;

static EngineType parseEngine (const juce::String& s)
{
    if (s == "transient") return EngineType::rubberBandR3Short;
    if (s == "classic")   return EngineType::rubberBandR2;
    if (s == "fast")      return EngineType::signalsmith;
    return EngineType::rubberBandR3;
}

static bool loadFile (const juce::File& f, juce::AudioBuffer<float>& buf, double& sr)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return false;
    buf.setSize ((int) std::min (2u, r->numChannels), (int) r->lengthInSamples);
    r->read (&buf, 0, (int) r->lengthInSamples, 0, true, buf.getNumChannels() > 1);
    sr = r->sampleRate;
    return true;
}

static bool saveWav (const juce::File& f, const juce::AudioBuffer<float>& buf, double sr)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
    if (os == nullptr) return false;
    auto opts = juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (buf.getNumChannels()).withBitsPerSample (24);
    auto w = wav.createWriterFor (os, opts);
    if (w == nullptr) return false;
    return w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
}

/** Streams through the realtime engine path in small blocks (as the audio callback does). */
static void renderRealtime (const juce::AudioBuffer<float>& in, double sr, const RenderSettings& s,
                            juce::AudioBuffer<float>& out, int block = 512)
{
    WarpMap wm;
    wm.setSourceLength (in.getNumSamples() / sr);
    wm.setMarkers (s.markers);
    const auto tm = TimeMap::fromMap (wm, s.speed, sr, sr);
    const auto outLen = (int) std::llround (tm.totalOutputSamples());

    auto e = StretchEngine::create (s.engine);
    e->prepare (in.getNumChannels(), sr, block, true);
    e->setParams (s.params);
    SourceAudio src { in.getArrayOfReadPointers(), in.getNumChannels(), in.getNumSamples() };
    e->start (src, tm, 0);

    out.setSize (in.getNumChannels(), outLen);
    std::vector<float*> ptrs ((size_t) in.getNumChannels());
    for (int pos = 0; pos < outLen; pos += block)
    {
        const int n = std::min (block, outLen - pos);
        for (int c = 0; c < in.getNumChannels(); ++c) ptrs[(size_t) c] = out.getWritePointer (c, pos);
        e->render (src, tm, pos, ptrs.data(), n);
    }
}

static int syncTest (EngineType engine, bool realtime)
{
    const double sr = 44100.0;
    const int len = (int) (sr * 20.0);
    juce::AudioBuffer<float> clicks (1, len);
    clicks.clear();
    std::vector<double> clickTimes;
    for (double t = 0.25; t < 19.5; t += 0.5)
    {
        clickTimes.push_back (t);
        const int p = (int) (t * sr);
        for (int i = 0; i < 300; ++i)
            clicks.setSample (0, p + i, 0.8f * std::exp (-i / 60.0f) * std::sin (i * 0.9f));
    }

    RenderSettings s;
    s.engine = engine;
    s.speed = 1.1;
    // heavy warping: alternate slow/fast segments
    s.markers = { { 2.0, 2.6 }, { 4.0, 3.9 }, { 7.0, 8.4 }, { 10.0, 10.2 }, { 14.0, 15.5 }, { 16.0, 16.6 } };

    juce::AudioBuffer<float> out;
    if (realtime) renderRealtime (clicks, sr, s, out);
    else          renderOffline (clicks, sr, s, out);

    WarpMap wm;
    wm.setSourceLength (len / sr);
    wm.setMarkers (s.markers);
    const auto tm = TimeMap::fromMap (wm, s.speed, sr, sr);

    const auto res = analyseAudio (out, sr);
    double maxErr = 0.0, sumErr = 0.0;
    int matched = 0;
    for (auto ct : clickTimes)
    {
        const double expected = tm.outSampleForSource (ct * sr) / sr;
        double best = 1.0e9;
        for (auto& tr : res.transients)
            if (std::abs (tr.time - expected) < std::abs (best)) best = tr.time - expected;
        if (std::getenv ("VERBOSE")) std::cout << juce::String (ct, 2) << "->" << juce::String (expected, 3) << ": " << juce::String (best * 1000.0, 1) << "  ";
        if (std::abs (best) < 0.1)
        {
            ++matched;
            maxErr = std::max (maxErr, std::abs (best));
            sumErr += std::abs (best);
        }
    }
    if (std::getenv ("VERBOSE")) std::cout << "\n";
    std::cout << engineName (engine) << (realtime ? " [realtime]" : " [offline]")
              << ": matched " << matched << "/" << clickTimes.size()
              << "  mean err " << juce::String (1000.0 * sumErr / std::max (1, matched), 2) << " ms"
              << "  max err " << juce::String (1000.0 * maxErr, 2) << " ms"
              << "  len " << juce::String (out.getNumSamples() / sr, 3) << " s (expected "
              << juce::String (tm.totalOutputSamples() / sr, 3) << ")\n";
    return maxErr < 0.025 && matched == (int) clickTimes.size() ? 0 : 1;
}


//==============================================================================
static void addTone (juce::AudioBuffer<float>& b, double sr, double start, double dur, double midi, float amp)
{
    const double f = 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);
    const int s0 = (int) (start * sr), n = (int) (dur * sr);
    for (int i = 0; i < n && s0 + i < b.getNumSamples(); ++i)
    {
        const double t = i / sr;
        const double env = std::min (1.0, t * 40.0) * std::exp (-t * 1.2) * std::min (1.0, (dur - t) * 30.0);
        double v = 0;
        for (int h = 1; h <= 5; ++h) v += std::sin (juce::MathConstants<double>::twoPi * f * h * t) / (h * h);
        b.addSample (0, s0 + i, (float) (v * env * amp));
    }
}

/** Synthesises a cadence in every key and checks the detector. */
static int keyTest()
{
    const double sr = 44100.0;
    int correct = 0, relative = 0;
    for (int mode = 0; mode < 2; ++mode)
        for (int tonic = 0; tonic < 12; ++tonic)
        {
            juce::AudioBuffer<float> b (1, (int) (sr * 8.5));
            b.clear();
            // scale degrees (semitones from tonic) of each chord root and quality
            const int majorRoots[] = { 0, 5, 7, 0, 9, 5, 7, 0 };
            const int minorRoots[] = { 0, 5, 7, 0, 8, 5, 7, 0 };
            for (int c = 0; c < 8; ++c)
            {
                const int root = (mode == 0 ? majorRoots : minorRoots)[c];
                bool minorChord;
                if (mode == 0) minorChord = (root == 9);
                else           minorChord = (root == 0 || root == 5);   // i, iv minor; V and VI major
                const double base = 48 + tonic + root;
                const double t = c * 1.0;
                addTone (b, sr, t, 1.0, base - 12, 0.25f);                  // bass
                addTone (b, sr, t, 1.0, base, 0.18f);
                addTone (b, sr, t, 1.0, base + (minorChord ? 3 : 4), 0.18f);
                addTone (b, sr, t, 1.0, base + 7, 0.18f);
            }
            const MusicalKey expected { tonic, mode == 1, 1.0f };
            const auto k = detectKey (b, sr);
            const bool ok = k == expected;
            const bool rel = ! ok && keyShiftSemitones (k, expected) == 0;
            correct += ok ? 1 : 0;
            relative += rel ? 1 : 0;
            if (! ok) std::cout << "  " << keyName (expected) << " detected as " << keyName (k) << (rel ? " (relative)" : "") << "\n";
        }
    std::cout << "key detection: " << correct << "/24 exact, " << relative << " relative-key confusions\n";

    // shift arithmetic
    int fails = 0;
    auto expectShift = [&] (const char* a, const char* b, int want)
    {
        const int got = keyShiftSemitones (parseKey (a), parseKey (b));
        if (got != want) { std::cout << "  shift " << a << " -> " << b << " = " << got << " (want " << want << ")\n"; ++fails; }
    };
    expectShift ("Am", "Cm", 3);
    expectShift ("Am", "C", 0);
    expectShift ("C", "G", -5);
    expectShift ("F#m", "Ebm", -3);
    expectShift ("Bb", "E", -6);
    expectShift ("E", "Dm", 1);   // D min -> relative F maj, E -> F = +1
    std::cout << "key shift arithmetic: " << (fails == 0 ? "ok" : "FAIL") << "\n";
    return (correct >= 20 && fails == 0) ? 0 : 1;
}

/** Humanised drum hits -> auto-warp -> render -> hits must land on the grid. */
static int quantizeTest()
{
    const double sr = 44100.0, bpm = 120.0, beat = 60.0 / bpm;
    juce::Random rng (7);
    juce::AudioBuffer<float> b (1, (int) (sr * 16.5));
    b.clear();
    std::vector<double> played;
    for (int k = 1; k < 32; ++k)
    {
        const double t = k * beat + (rng.nextDouble() - 0.5) * 0.06;   // +-30 ms timing error
        played.push_back (t);
        const int p = (int) (t * sr);
        for (int i = 0; i < 2000; ++i)
            b.setSample (0, p + i, 0.8f * std::exp (-i / 300.0f) * std::sin (i * (0.05f + 0.1f * std::exp (-i / 200.0f))));
    }

    const auto a = analyseAudio (b, sr);
    std::cout << "detected " << a.bpm << " BPM, " << a.transients.size() << " transients\n";
    const auto markers = quantizeToGrid (a.transients, bpm, 0.0, b.getNumSamples() / sr, 1, 1.0);

    RenderSettings rs;
    rs.engine = EngineType::rubberBandR3;
    rs.markers = markers;
    juce::AudioBuffer<float> out;
    renderOffline (b, sr, rs, out);
    const auto res = analyseAudio (out, sr);

    double maxErr = 0, sumBefore = 0, sumAfter = 0;
    int matched = 0;
    for (int k = 1; k < 32; ++k)
    {
        const double grid = k * beat;
        sumBefore += std::abs (played[(size_t) k - 1] - grid);
        double best = 1e9;
        for (auto& t : res.transients)
            if (std::abs (t.time - grid) < std::abs (best)) best = t.time - grid;
        if (std::abs (best) < 0.1) { ++matched; maxErr = std::max (maxErr, std::abs (best)); sumAfter += std::abs (best); }
    }
    std::cout << "markers " << markers.size() << ", timing error before " << juce::String (1000.0 * sumBefore / 31, 1)
              << " ms avg, after " << juce::String (1000.0 * sumAfter / std::max (1, matched), 1) << " ms avg (max "
              << juce::String (1000.0 * maxErr, 1) << " ms), matched " << matched << "/31\n";
    return (matched == 31 && maxErr < 0.012 && markers.size() >= 28) ? 0 : 1;
}

/** Project file round trip. */
static int projectTest()
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("re100r_projecttest");
    dir.createDirectory();
    const auto audio = dir.getChildFile ("audio/loop.wav");
    audio.create();
    const auto projFile = dir.getChildFile ("song.re100r");

    ProjectState a;
    a.audioFile = audio;
    a.engine = EngineType::signalsmith;
    a.tempoPercent = 108.5; a.sourceBpm = 118.04; a.gridOffset = -0.0054;
    a.pitch = 3.0; a.formant = -1.5; a.gainDb = -2.0; a.keepFormants = true;
    a.markers = { { 1.0, 1.1 }, { 2.5, 2.4 }, { 7.25, 8.0 } };
    a.loopOn = true; a.loopStart = 1.0; a.loopEnd = 4.0;
    a.edit.trimStart = 0.5; a.edit.trimEnd = 12.0; a.edit.fadeIn = 0.05; a.edit.fadeOut = 1.0;
    a.reversed = true; a.clickOn = true; a.clickVolumeDb = -6.0; a.snap = false; a.sourceKey = "C# min";
    projFile.replaceWithText (a.toJson (projFile));

    ProjectState b;
    auto err = b.fromJson (projFile.loadFileAsString(), projFile);
    bool ok = err.isEmpty() && b.audioFile == a.audioFile && b.engine == a.engine && b.tempoPercent == a.tempoPercent
              && b.sourceBpm == a.sourceBpm && b.gridOffset == a.gridOffset && b.pitch == a.pitch && b.formant == a.formant
              && b.gainDb == a.gainDb && b.keepFormants && b.markers == a.markers && b.loopOn && b.loopStart == 1.0
              && b.loopEnd == 4.0 && b.edit == a.edit && b.reversed && b.clickOn && b.clickVolumeDb == -6.0 && ! b.snap
              && b.sourceKey == a.sourceKey;
    std::cout << "round trip: " << (ok ? "ok" : "FAIL " + err) << "\n";

    // moved folder: the relative path must be found
    const auto moved = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("re100r_projecttest_moved");
    moved.deleteRecursively();
    dir.moveFileTo (moved);
    ProjectState c;
    err = c.fromJson (moved.getChildFile ("song.re100r").loadFileAsString(), moved.getChildFile ("song.re100r"));
    const bool relOk = err.isEmpty() && c.audioFile == moved.getChildFile ("audio/loop.wav");
    std::cout << "relative audio path after moving the folder: " << (relOk ? "ok" : "FAIL") << "\n";
    moved.deleteRecursively();

    ProjectState d;
    const bool badOk = d.fromJson ("{ not json", projFile).isNotEmpty();
    std::cout << "invalid file rejected: " << (badOk ? "ok" : "FAIL") << "\n";
    return ok && relOk && badOk ? 0 : 1;
}

/** Drives the real playback engine (as the audio device would) and checks transport behaviour. */
struct FakeDevice final : juce::AudioIODevice
{
    FakeDevice() : juce::AudioIODevice ("fake", "fake") {}
    juce::StringArray getOutputChannelNames() override { return { "L", "R" }; }
    juce::StringArray getInputChannelNames() override { return {}; }
    juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 512 }; }
    int getDefaultBufferSize() override { return 512; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return 512; }
    double getCurrentSampleRate() override { return 48000.0; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return 3; }
    juce::BigInteger getActiveInputChannels() const override { return 0; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }
};

static int engineTest()
{
    juce::ScopedJuceInitialiser_GUI init;
    int failures = 0;
    auto check = [&] (bool ok, const char* what) { std::cout << (ok ? "  ok    " : "  FAIL  ") << what << "\n"; failures += ok ? 0 : 1; };

    for (int et = 0; et < (int) EngineType::numEngines; ++et)
    {
        std::cout << engineName ((EngineType) et) << "\n";
        AudioEngine eng;
        FakeDevice dev;
        eng.audioDeviceAboutToStart (&dev);
        eng.setEngineType ((EngineType) et);

        const double sr = 44100.0;
        juce::AudioBuffer<float> buf (2, (int) (sr * 6.0));
        for (int i = 0; i < buf.getNumSamples(); ++i)
            buf.setSample (0, i, 0.5f * std::sin (i * 0.05f)), buf.setSample (1, i, 0.5f * std::sin (i * 0.031f));
        eng.setSource (std::move (buf), sr);

        WarpMap wm;
        wm.setSourceLength (6.0);
        wm.addMarkerAtSource (2.0);
        wm.moveMarkerWarped (0, 3.0);  // first 2 s slowed to 3 s
        eng.setWarpMap (wm);
        eng.setSpeed (1.25);
        eng.setParams ({ 3.0f, 0.0f, true });

        juce::AudioBuffer<float> out (2, 512);
        juce::AudioIODeviceCallbackContext ctx {};
        auto run = [&] (int blocks)
        {
            float peak = 0;
            for (int b = 0; b < blocks; ++b)
            {
                eng.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, 512, ctx);
                peak = std::max (peak, out.getMagnitude (0, 512));
            }
            return peak;
        };

        run (4);
        check (eng.getSourcePosition() == 0.0, "stopped: position stays at 0");
        eng.play();
        const float p1 = run (94);  // ~1 s at 48k
        const double pos1 = eng.getSourcePosition();
        // 1 s output * 1.25 speed = 1.25 s warped, slowed segment => 1.25 * 2/3 = 0.833 s source
        check (p1 > 0.1f, "playing produces audio");
        check (std::abs (pos1 - 0.8355) < 0.02, ("source position follows warp map (" + juce::String (pos1, 4) + ")").toRawUTF8());

        eng.seekToSource (4.0);
        run (2);
        check (std::abs (eng.getSourcePosition() - 4.0 - 2 * 512 / 48000.0 * 1.25) < 0.01, "seek while playing");

        wm.moveMarkerWarped (0, 2.5);
        eng.setWarpMap (wm);
        const double before = eng.getSourcePosition();
        run (1);
        check (std::abs (eng.getSourcePosition() - before - 512 / 48000.0 * 1.25) < 0.005, "map edit keeps source position continuous");

        eng.setEngineType ((EngineType) ((et + 1) % (int) EngineType::numEngines));
        check (run (10) > 0.1f, "engine switch while playing");

        run (300);
        check (! eng.isPlaying(), "stops at the end");

        eng.setLoop (true, 1.0, 1.5);
        eng.seekToSource (1.0);
        eng.play();
        double maxPos = 0, minPos = 10;
        for (int b = 0; b < 200; ++b)
        {
            run (1);
            maxPos = std::max (maxPos, eng.getSourcePosition());
            minPos = std::min (minPos, eng.getSourcePosition());
        }
        check (eng.isPlaying() && maxPos <= 1.52 && minPos >= 0.99, "loop region wraps");

        eng.setBypass (true);
        check (run (20) > 0.1f, "bypass plays");
        eng.setBypass (false);
        check (run (20) > 0.1f, "back from bypass");

        // trim: playback must start at the trim start and stop at the trim end
        eng.setLoop (false, 0.0, 0.0);
        eng.pause();
        EditRegion er;
        er.trimStart = 2.5; er.trimEnd = 3.0; er.fadeIn = 0.05; er.fadeOut = 0.05;
        eng.setEditRegion (er);
        eng.seekToSource (0.0);
        eng.play();
        run (1);
        check (eng.getSourcePosition() >= 2.5 && eng.getSourcePosition() < 2.6, "play starts at trim start");
        eng.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, 512, ctx);
        run (100);
        check (! eng.isPlaying() && std::abs (eng.getSourcePosition() - 3.0) < 0.02, "stops at trim end");
        eng.setEditRegion ({});

        // metronome on silence
        if (et == 0)
        {
            juce::AudioBuffer<float> silent (1, (int) (sr * 4.0));
            silent.clear();
            eng.setSource (std::move (silent), sr);
            WarpMap flat;
            flat.setSourceLength (4.0);
            eng.setWarpMap (flat);
            eng.setSpeed (1.0);
            eng.setGrid (120.0, 0.0);
            eng.setMetronome (true, 0.0f);
            eng.seekToSource (0.0);
            eng.play();
            int clicks = 0;
            long long sampleIdx = 0, lastClick = -1000000;
            juce::AudioBuffer<float> big (2, 512);
            for (int b2 = 0; b2 < 94 * 2; ++b2)   // ~2 s
            {
                eng.audioDeviceIOCallbackWithContext (nullptr, 0, big.getArrayOfWritePointers(), 2, 512, ctx);
                for (int i = 0; i < 512; ++i, ++sampleIdx)
                    if (std::abs (big.getSample (0, i)) > 0.2f && sampleIdx - lastClick > (long long) (0.1 * sr))
                    {
                        ++clicks;
                        lastClick = sampleIdx;
                    }
            }
            check (clicks >= 3 && clicks <= 5, ("metronome clicks on the beat grid (" + juce::String (clicks) + " in 2 s)").toRawUTF8());
            eng.setMetronome (false, 0.0f);
        }
    }
    return failures;
}

int main (int argc, char** argv)
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (argv[i]);
    if (args.isEmpty())
    {
        std::cout << "usage: re100r-cli render|analyse|synctest ...\n";
        return 1;
    }

    RenderSettings s;
    bool realtime = false;
    for (int i = 0; i < args.size(); ++i)
    {
        const auto& a = args[i];
        auto next = [&] { return i + 1 < args.size() ? args[++i] : juce::String(); };
        if (a == "--engine")        s.engine = parseEngine (next());
        else if (a == "--speed")    s.speed = next().getDoubleValue();
        else if (a == "--pitch")    s.params.pitchSemitones = next().getFloatValue();
        else if (a == "--formant")  s.params.formantSemitones = next().getFloatValue();
        else if (a == "--preserve") s.params.preserveFormants = true;
        else if (a == "--realtime") realtime = true;
        else if (a == "--trim")     { const auto t = next(); s.edit.trimStart = t.upToFirstOccurrenceOf (":", false, false).getDoubleValue();
                                      s.edit.trimEnd = t.fromFirstOccurrenceOf (":", false, false).getDoubleValue(); }
        else if (a == "--fade")     { const auto t = next(); s.edit.fadeIn = t.upToFirstOccurrenceOf (":", false, false).getDoubleValue();
                                      s.edit.fadeOut = t.fromFirstOccurrenceOf (":", false, false).getDoubleValue(); }
        else if (a == "--marker")
        {
            const auto m = next();
            s.markers.push_back ({ m.upToFirstOccurrenceOf (":", false, false).getDoubleValue(),
                                   m.fromFirstOccurrenceOf (":", false, false).getDoubleValue() });
        }
    }

    if (args[0] == "enginetest")
        return engineTest();
    if (args[0] == "projecttest")
        return projectTest();
    if (args[0] == "keytest")
        return keyTest();
    if (args[0] == "quantizetest")
        return quantizeTest();

    if (args[0] == "batch")
    {
        // re100r-cli batch [--bpm 128] [--key Cm] [--engine pro] [--format wav24] [--out dir] files...
        BatchSettings bs;
        bs.matchTempo = false;
        juce::StringArray files;
        for (int i = 1; i < args.size(); ++i)
        {
            const auto& a = args[i];
            auto next = [&] { return i + 1 < args.size() ? args[++i] : juce::String(); };
            if (a == "--bpm") { bs.matchTempo = true; bs.targetBpm = next().getDoubleValue(); }
            else if (a == "--key") bs.targetKey = parseKey (next());
            else if (a == "--pitch") bs.extraPitch = next().getDoubleValue();
            else if (a == "--engine") bs.engine = parseEngine (next());
            else if (a == "--format") bs.format = parseExportFormat (next());
            else if (a == "--out") bs.outputFolder = juce::File::getCurrentWorkingDirectory().getChildFile (next());
            else if (a == "--normalise") bs.normalise = true;
            else if (a == "--preserve") bs.preserveFormants = true;
            else if (a == "--speed" || a == "--formant" || a == "--marker" || a == "--trim" || a == "--fade") ++i;
            else if (! a.startsWith ("--")) files.add (a);
        }
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        int fails = 0;
        for (auto& f : files)
        {
            const auto r = processBatchFile (juce::File::getCurrentWorkingDirectory().getChildFile (f), bs, fm);
            std::cout << f << ": " << (r.ok ? "ok" : "FAILED " + r.error) << "  bpm " << r.detectedBpm << "  key "
                      << keyName (r.detectedKey) << "  speed " << r.speed << "  pitch " << r.pitch
                      << (r.ok ? "  -> " + r.output.getFullPathName() : juce::String()) << "\n";
            fails += r.ok ? 0 : 1;
        }
        return fails;
    }

    if (args[0] == "synctest")
    {
        if (args.contains ("--one")) return syncTest (s.engine, realtime);
        int fails = 0;
        for (int e = 0; e < (int) EngineType::numEngines; ++e)
        {
            fails += syncTest ((EngineType) e, false);
            fails += syncTest ((EngineType) e, true);
        }
        return fails;
    }

    if (args.size() < 2) return 1;
    juce::AudioBuffer<float> in;
    double sr = 0;
    if (! loadFile (juce::File::getCurrentWorkingDirectory().getChildFile (args[1]), in, sr))
    {
        std::cerr << "cannot read " << args[1] << "\n";
        return 1;
    }

    if (args[0] == "analyse")
    {
        const auto r = analyseAudio (in, sr);
        std::cout << "duration " << in.getNumSamples() / sr << " s, " << r.transients.size()
                  << " transients, bpm " << r.bpm << ", first beat " << r.firstBeat
                  << ", key " << keyName (r.key) << " (confidence " << r.key.confidence << ")\n";
        if (args.contains ("--list"))
            for (auto& t : r.transients) std::cout << "  " << t.time << "  " << t.strength << "\n";
        return 0;
    }

    if (args[0] == "render" && args.size() >= 3)
    {
        juce::AudioBuffer<float> out;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        if (realtime) renderRealtime (in, sr, s, out);
        else if (! renderOffline (in, sr, s, out)) { std::cerr << "render failed\n"; return 1; }
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        std::cout << engineName (s.engine) << ": " << in.getNumSamples() / sr << " s -> "
                  << out.getNumSamples() / sr << " s in " << (t1 - t0) / 1000.0 << " s\n";
        return saveWav (juce::File::getCurrentWorkingDirectory().getChildFile (args[2]), out, sr) ? 0 : 1;
    }
    return 1;
}
