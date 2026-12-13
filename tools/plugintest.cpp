// Minimal VST3 host that checks the RE-100R plugin the way a DAW uses it:
//   re100r-plugintest <path to RE-100R.vst3> [--gui]
// - loads the plugin, restores a session (click track at 100 BPM, bar 1 at 0.25 s, placed at DAW bar 2)
// - plays the "DAW" at 125 BPM and checks that every click lands on the DAW beat
// - a DAW loop that wraps inside a block, then a relocate
// - state save -> new instance -> restore gives the same session
// - automation of the pitch parameter reaches the session
// - (--gui) opens and closes the editor twice

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "Project.h"

#include <iostream>
#include <thread>

using namespace re100r;

namespace
{
    int failures = 0;
    void check (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  ok    " : "  FAIL  ") << what << std::endl;
        failures += ok ? 0 : 1;
    }

    void pump (int ms)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (juce::Time::getMillisecondCounter() < end)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
    }

    struct Transport final : juce::AudioPlayHead
    {
        double ppq = 0.0, bpm = 125.0;
        bool playing = false, looping = false;
        double loopStart = 0.0, loopEnd = 0.0;
        double rate = 48000.0;

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo p;
            p.setBpm (bpm);
            p.setTimeSignature (TimeSignature { 4, 4 });
            p.setPpqPosition (ppq);
            p.setTimeInSeconds (ppq * 60.0 / bpm);
            p.setTimeInSamples ((int64_t) std::llround (ppq * 60.0 / bpm * rate));
            p.setIsPlaying (playing);
            p.setIsLooping (looping);
            if (looping) p.setLoopPoints (LoopPoints { loopStart, loopEnd });
            return p;
        }
    };

    // a hosted VST3's state is wrapped by JUCE's host: <VST3PluginState><IComponent>base64</IComponent>...
    juce::String sessionOf (juce::AudioPluginInstance& p)
    {
        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        if (xml == nullptr) return {};
        juce::MemoryBlock comp;
        if (auto* c = xml->getChildByName ("IComponent"))
            comp.fromBase64Encoding (c->getAllSubText());
        const auto t = juce::ValueTree::readFromData (comp.getData(), comp.getSize());
        return t.getProperty ("session").toString();
    }

    void setSession (juce::AudioPluginInstance& p, const juce::String& json)
    {
        juce::ValueTree t ("RE100R");
        t.setProperty ("session", json, nullptr);
        juce::MemoryBlock comp;
        {
            juce::MemoryOutputStream mos (comp, false);
            t.writeToStream (mos);
        }
        juce::XmlElement state ("VST3PluginState");
        state.createNewChildElement ("IComponent")->addTextElement (comp.toBase64Encoding());
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (state, mb);
        p.setStateInformation (mb.getData(), (int) mb.getSize());
    }

    std::vector<double> onsets (const std::vector<float>& x, double sr)
    {
        std::vector<double> r;
        int quiet = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (std::abs (x[i]) > 0.15f)
            {
                if (quiet > (int) (0.1 * sr)) r.push_back ((double) i / sr);
                quiet = 0;
            }
            else ++quiet;
        }
        return r;
    }
}

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: re100r-plugintest <RE-100R.vst3> [--gui]\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File pluginFile = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);
    const bool gui = argc > 2 && juce::String (argv[2]) == "--gui";

    // ---- a click track: one click per beat at 100 BPM, bar 1 at 0.25 s
    const double sr = 48000.0, srcBpm = 100.0, offset = 0.25;
    const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("re100r_plugintest_clicks.wav");
    {
        juce::AudioBuffer<float> b (2, (int) (sr * 12.0));
        b.clear();
        for (double t = offset; t < 11.5; t += 60.0 / srcBpm)
            for (int i = 0; i < (int) (0.004 * sr); ++i)
                for (int c = 0; c < 2; ++c)
                    b.setSample (c, (int) std::llround (t * sr) + i,
                                 0.8f * (float) (std::sin (i * 2.0 * juce::MathConstants<double>::pi * 2000.0 / sr) * std::exp (-i / (0.0015 * sr))));
        wav.deleteFile();
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::OutputStream> os (wav.createOutputStream().release());
        auto writer = fmt.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }

    // ---- load the plugin
    juce::AudioPluginFormatManager formats;
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::OwnedArray<juce::PluginDescription> types;
    formats.getFormat (0)->findAllTypesForFile (types, pluginFile.getFullPathName());
    check (types.size() == 1, "plugin found in " + pluginFile.getFileName());
    if (types.isEmpty()) return 1;
    std::cout << "  " << types[0]->name << " by " << types[0]->manufacturerName << ", version " << types[0]->version
              << ", " << (types[0]->isInstrument ? "instrument" : "effect") << std::endl;
    check (types[0]->isInstrument, "registers as an instrument");

    juce::String err;
    auto plugin = formats.createPluginInstance (*types[0], sr, 512, err);
    check (plugin != nullptr, "instance created " + err);
    if (plugin == nullptr) return 1;
    check (plugin->getParameters().size() >= 3, "automatable parameters: " + juce::String (plugin->getParameters().size()));

    // ---- restore a session: audio at DAW bar 2, DAW sync on
    ProjectState st;
    st.audioFile = wav;
    st.sourceBpm = srcBpm;
    st.gridOffset = offset;
    st.hostSync = true;
    st.startBar = 2;
    st.startOnPlay = false;
    setSession (*plugin, st.toJson ({}));
    pump (2500);

    const juce::String restored = sessionOf (*plugin);
    if (std::getenv ("VERBOSE") != nullptr) std::cout << restored << std::endl;
    check (restored.contains ("re100r_plugintest_clicks.wav") && restored.contains ("\"startBar\": 2"), "session restored");

    // ---- play the DAW at 125 BPM from the start, with a loop 12..16 (wrap inside a block)
    Transport tr;
    tr.rate = sr;
    plugin->setPlayHead (&tr);
    plugin->setPlayConfigDetails (0, 2, sr, 480);
    plugin->prepareToPlay (sr, 480);

    juce::AudioBuffer<float> buf (2, 480);
    juce::MidiBuffer midi;
    auto render = [&] (double seconds, std::vector<float>& out, std::vector<double>& ppqAt)
    {
        const int blocks = (int) (seconds * sr / 480);
        for (int b = 0; b < blocks; ++b)
        {
            buf.clear();
            plugin->processBlock (buf, midi);
            for (int i = 0; i < 480; ++i)
            {
                out.push_back (buf.getSample (0, i));
                double q = tr.ppq + i * tr.bpm / 60.0 / sr;
                if (tr.looping && q >= tr.loopEnd) q = tr.loopStart + (q - tr.loopEnd);
                ppqAt.push_back (q);
            }
            tr.ppq += 480 * tr.bpm / 60.0 / sr;
            if (tr.looping && tr.ppq >= tr.loopEnd) tr.ppq = tr.loopStart + (tr.ppq - tr.loopEnd);
        }
    };

    auto checkBeats = [&] (const std::vector<float>& out, const std::vector<double>& ppqAt, const juce::String& what, size_t minClicks = 8)
    {
        // every click must sit on a DAW beat: source beat k -> DAW beat 4 + k
        const auto got = onsets (out, sr);
        int onBeat = 0;
        double worst = 0.0;
        for (double t : got)
        {
            const double q = ppqAt[(size_t) std::min ((double) ppqAt.size() - 1, t * sr)];
            const double err = std::abs (q - std::round (q)) * 60.0 / tr.bpm;
            worst = std::max (worst, err);
            if (err < 0.010 && std::round (q) >= 4.0) ++onBeat;
        }
        check (got.size() >= minClicks && onBeat == (int) got.size(),
               what + ": " + juce::String (onBeat) + "/" + juce::String ((int) got.size()) + " clicks on DAW beats, worst "
                   + juce::String (worst * 1000.0, 1) + " ms");
        return got.size();
    };

    {
        // stopped: silence
        std::vector<float> out; std::vector<double> q;
        render (0.5, out, q);
        float peak = 0; for (float v : out) peak = std::max (peak, std::abs (v));
        check (peak < 1.0e-4f, "DAW stopped: silence");
    }
    {
        tr.playing = true; tr.ppq = 0.0;
        std::vector<float> out; std::vector<double> q;
        render (6.0, out, q);
        // nothing before DAW beat 4 minus the 0.25 s pickup
        bool silent = true;
        const double firstSound = (4.0 - offset * srcBpm / 60.0) * 60.0 / tr.bpm;
        for (size_t i = 0; i + (size_t) (0.01 * sr) < (size_t) (firstSound * sr); ++i)
            if (std::abs (out[i]) > 0.01f) silent = false;
        check (silent, "silence before the audio's start bar");
        checkBeats (out, q, "DAW play at 125 BPM, audio at 100 BPM");
    }
    {
        tr.looping = true; tr.loopStart = 12.0; tr.loopEnd = 15.9;   // loop end is not on a block boundary
        std::vector<float> out; std::vector<double> q;
        render (6.0, out, q);
        checkBeats (out, q, "DAW loop 12 - 15.9");
        tr.looping = false;
    }
    {
        tr.ppq = 9.0; tr.bpm = 90.0;    // relocate + tempo change
        std::vector<float> out; std::vector<double> q;
        render (4.0, out, q);
        checkBeats (out, q, "DAW relocate to beat 9 at 90 BPM", 5);
    }

    // ---- "Start: on DAW play" (the default): the DAW at 52.4.1 -> the audio's bar 1 on bar 53, then back
    {
        tr.playing = false;
        std::vector<float> o0; std::vector<double> q0;
        render (0.2, o0, q0);                       // DAW stopped
        st.startOnPlay = true;
        setSession (*plugin, st.toJson ({}));
        pump (2500);
        tr.bpm = 125.0; tr.ppq = 207.0; tr.playing = true;
        std::vector<float> out; std::vector<double> q;
        render (5.0, out, q);
        const auto got = onsets (out, sr);
        const double first = got.empty() ? -1.0 : q[(size_t) (got.front() * sr)];
        check (std::abs (first - 208.0) < 0.05, "start on DAW play at 52.4.1: first click on bar 53 (DAW beat " + juce::String (first, 2) + ")");
        checkBeats (out, q, "start on DAW play: clicks on DAW beats");
        tr.playing = false;
        std::vector<float> o2; std::vector<double> q2;
        render (0.2, o2, q2);
    }

    // ---- automation: pitch parameter -> session
    {
        auto* pitch = plugin->getParameters()[0];
        pitch->setValueNotifyingHost (0.75f);   // -24..24 -> +12
        std::vector<float> out; std::vector<double> q;
        render (0.2, out, q);                   // the DAW keeps processing
        pump (800);
        ProjectState ps;
        ps.fromJson (sessionOf (*plugin), {});
        check (std::abs (ps.pitch - 12.0) < 0.01, "pitch automation reaches the session (" + juce::String (ps.pitch) + " st)");
    }

    // ---- state round trip into a second instance
    {
        juce::MemoryBlock mb;
        plugin->getStateInformation (mb);
        auto second = formats.createPluginInstance (*types[0], sr, 512, err);
        second->setStateInformation (mb.getData(), (int) mb.getSize());
        pump (2500);
        ProjectState a, b;
        a.fromJson (sessionOf (*plugin), {});
        b.fromJson (sessionOf (*second), {});
        check (a.audioFile == b.audioFile && a.startBar == b.startBar && a.pitch == b.pitch && std::abs (a.sourceBpm - b.sourceBpm) < 1e-9,
               "state saved and restored in a new instance");
        second = nullptr;
    }

    // ---- Drag WAV: the processed audio is rendered on its own (after the edits settle)
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("RE-100R").getChildFile ("Rendered");
        auto findRendered = [&] { return dir.findChildFiles (juce::File::findFiles, false, "re100r_plugintest_clicks_*bpm_*.wav"); };
        for (auto& f : findRendered()) f.deleteFile();

        juce::Array<juce::File> files;
        for (int i = 0; i < 300 && files.isEmpty(); ++i)
        {
            pump (100);
            files = findRendered();
        }
        check (files.size() == 1, "Drag WAV rendered " + (files.isEmpty() ? juce::String ("nothing") : files[0].getFileName()));
        if (files.size() == 1)
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (files[0]));
            const auto name = files[0].getFileNameWithoutExtension();
            const double bpm = name.fromFirstOccurrenceOf ("clicks_", false, false).upToFirstOccurrenceOf ("bpm", false, false).getDoubleValue();
            const double expected = 12.0 * srcBpm / juce::jmax (1.0, bpm);
            const double got = r != nullptr ? (double) r->lengthInSamples / r->sampleRate : 0.0;
            check (r != nullptr && r->numChannels == 2 && r->bitsPerSample == 24 && std::abs (got - expected) < 0.02 * expected,
                   "rendered WAV: " + juce::String (got, 3) + " s at " + juce::String (bpm) + " BPM (expected " + juce::String (expected, 3) + " s)");
            r = nullptr;

            // a change after the render: a new WAV is rendered, the earlier one stays (the DAW may use it)
            const auto first = files[0];
            plugin->getParameters()[0]->setValueNotifyingHost (0.5f);   // pitch back to 0 st
            {
                std::vector<float> out; std::vector<double> q;
                render (0.1, out, q);
            }
            juce::Array<juce::File> after;
            for (int i = 0; i < 300 && after.size() < 2; ++i)
            {
                pump (100);
                after = findRendered();
            }
            check (after.size() == 2 && first.existsAsFile(),
                   "re-rendered after a change (" + juce::String (after.size()) + " WAVs, the first one kept)");
            for (auto& f : after) f.deleteFile();
        }
    }

    if (gui)
    {
        for (int i = 0; i < 2; ++i)
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (plugin->createEditorAndMakeActive());
            check (ed != nullptr && ed->getWidth() >= 1280 && ed->getHeight() >= 600,
                   "editor opens (" + juce::String (ed != nullptr ? ed->getWidth() : 0) + " x " + juce::String (ed != nullptr ? ed->getHeight() : 0) + ")");
            if (i == 0 && std::getenv ("HOLD") != nullptr && ed != nullptr)
            {
                // keep it on screen for a screenshot
                juce::DocumentWindow w ("RE-100R (VST3)", juce::Colours::black, 0);
                w.setContentNonOwned (ed.get(), true);
                w.setTopLeftPosition (0, 0);
                w.setVisible (true);
                std::cout << "HOLDING" << std::endl;
                pump (juce::String (std::getenv ("HOLD")).getIntValue());
                w.clearContentComponent();
            }
            pump (300);
            ed = nullptr;
            pump (100);
        }
    }

    plugin->releaseResources();
    plugin = nullptr;
    pump (200);
    wav.deleteFile();
    std::cout << (failures == 0 ? "plugin test: ok" : "plugin test: FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
