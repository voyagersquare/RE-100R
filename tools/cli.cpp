// Command line renderer / test harness for the RE-100R DSP core.
//
//   re100r-cli render <in> <out.wav> [--engine pro|transient|classic|fast] [--speed 1.25]
//              [--pitch st] [--formant st] [--preserve] [--marker src:warped]... [--realtime]
//   re100r-cli analyse <in>
//   re100r-cli synctest [--engine ...]      (warps a click track and measures timing error)

#include "dsp/OfflineRenderer.h"
#include "dsp/Analysis.h"
#include "audio/AudioEngine.h"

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
        else if (a == "--marker")
        {
            const auto m = next();
            s.markers.push_back ({ m.upToFirstOccurrenceOf (":", false, false).getDoubleValue(),
                                   m.fromFirstOccurrenceOf (":", false, false).getDoubleValue() });
        }
    }

    if (args[0] == "enginetest")
        return engineTest();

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
                  << " transients, bpm " << r.bpm << ", first beat " << r.firstBeat << "\n";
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
