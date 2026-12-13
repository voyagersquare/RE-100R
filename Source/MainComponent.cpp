#include "MainComponent.h"
#include "dsp/OfflineRenderer.h"
#include "dsp/AudioFileIO.h"
#include "dsp/KeyDetection.h"

namespace re100r
{

namespace
{
    constexpr int headerH = 76;
    constexpr int stripH = 38;
    constexpr int footerH = 24;
    constexpr int meterW = 104;
    constexpr int keyIdBase = 1000;     // popup ids for the 24 keys: base + tonic + (minor ? 12 : 0)
    constexpr int sourceKeyIdBase = 2000;

    juce::String signedValue (double v, int decimals, const juce::String& unit)
    {
        return (v > 0.00001 ? "+" : "") + juce::String (v, decimals) + unit;
    }

    double parseNumber (const juce::String& s)
    {
        return s.retainCharacters ("-+0123456789.,").replaceCharacter (',', '.').getDoubleValue();
    }

    juce::String arrow() { return juce::String::fromUTF8 ("\xe2\x86\x92"); }

    juce::String msText (double seconds)
    {
        return seconds >= 1.0 ? juce::String (seconds, seconds == std::floor (seconds) ? 0 : 1) + " s"
                              : juce::String ((int) std::round (seconds * 1000.0)) + " ms";
    }

    juce::String subdivName (int s) { return "1/" + juce::String (4 * s); }

    //==========================================================================
    class ExportJob final : public juce::ThreadWithProgressWindow
    {
    public:
        ExportJob (const juce::AudioBuffer<float>& src, double sr, RenderSettings rs, juce::File f, ExportFormat fmt)
            : ThreadWithProgressWindow ("Exporting " + f.getFileName(), true, true),
              source (src), sampleRate (sr), settings (std::move (rs)), file (std::move (f)), format (fmt) {}

        void run() override
        {
            setStatusMessage ("Rendering...");
            juce::AudioBuffer<float> out;
            const bool ok = renderOffline (source, sampleRate, settings, out, [this] (double p)
            {
                setProgress (p * 0.95);
                return ! threadShouldExit();
            });

            if (! ok)
            {
                error = threadShouldExit() ? juce::String() : juce::String ("Rendering failed.");
                return;
            }

            setStatusMessage ("Writing file...");
            writeAudioFile (file, out, sampleRate, format, error);
            setProgress (1.0);
        }

        void threadComplete (bool cancelled) override
        {
            if (! cancelled)
            {
                if (error.isNotEmpty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export failed", error);
                else
                    file.revealToUser();
            }
            delete this;
        }

    private:
        const juce::AudioBuffer<float>& source;
        double sampleRate;
        RenderSettings settings;
        juce::File file;
        ExportFormat format;
        juce::String error;
    };

    void addKeyItems (juce::PopupMenu& m, int idBase, const MusicalKey& ticked, bool enabled)
    {
        for (int minor = 0; minor < 2; ++minor)
        {
            juce::PopupMenu::Item header;
            m.addSectionHeader (minor ? "Minor" : "Major");
            for (int t = 0; t < 12; ++t)
            {
                const MusicalKey k { t, minor == 1, 1.0f };
                m.addItem (idBase + t + minor * 12, keyName (k), enabled, ticked.isValid() && ticked == k);
            }
        }
    }
}

//==============================================================================
/** Background render for the plugin's "Drag WAV" (works on a copy of the source, so loading
    another file while it runs is safe). The UI polls 'finished'. */
class WavRenderJob final : public juce::Thread
{
public:
    WavRenderJob (const juce::AudioBuffer<float>& src, double sr, RenderSettings rs, juce::File f, juce::String k)
        : juce::Thread ("RE-100R WAV render"), source (src), sampleRate (sr), settings (std::move (rs)),
          file (std::move (f)), key (std::move (k)) {}

    ~WavRenderJob() override { stopThread (5000); }

    void run() override
    {
        juce::AudioBuffer<float> out;
        ok = renderOffline (source, sampleRate, settings, out, [this] (double p)
        {
            progress = p * 0.97;
            return ! threadShouldExit();
        });

        if (threadShouldExit())
            ok = false;
        else if (! ok)
            error = "Rendering failed.";
        else
        {
            // write next to the target and rename, so a half-written file is never picked up
            file.getParentDirectory().createDirectory();
            const auto part = file.getSiblingFile (file.getFileNameWithoutExtension() + ".part");
            ok = writeAudioFile (part, out, sampleRate, ExportFormat::wav24, error) && part.moveFileTo (file);
            if (! ok && error.isEmpty())
                error = "Could not write " + file.getFullPathName();
            part.deleteFile();
        }
        progress = 1.0;
        finished = true;
    }

    const juce::AudioBuffer<float> source;
    const double sampleRate;
    const RenderSettings settings;
    const juce::File file;
    const juce::String key;
    std::atomic<double> progress { 0.0 };
    std::atomic<bool> finished { false };
    bool ok = false;
    juce::String error;
};

//==============================================================================
MainComponent::MainComponent (PluginBridge* pluginBridge)
    : plugin (pluginBridge),
      engine (pluginBridge == nullptr),
      tempoKnob ("TEMPO", 25.0, 400.0, 100.0, 0.1, [] (double v) { return juce::String (v, 1) + " %"; }),
      pitchKnob ("PITCH", -24.0, 24.0, 0.0, 0.01, [] (double v) { return signedValue (v, 2, " st"); }),
      formantKnob ("FORMANT", -12.0, 12.0, 0.0, 0.01, [] (double v) { return signedValue (v, 2, " st"); }),
      gainKnob ("OUT GAIN", -24.0, 12.0, 0.0, 0.1, [] (double v) { return signedValue (v, 1, " dB"); }),
      warpView (warpMap, peaks),
      spectrum (engine.getOutputFifo(), engine.getInputFifo())
{
    juce::PropertiesFile::Options o;
    o.applicationName = "RE-100R";
    o.folderName = "RE-100R";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    settings = std::make_unique<juce::PropertiesFile> (o);

    // ---- audio device (the plugin gets its audio from the DAW)
    if (plugin == nullptr)
    {
        auto xml = settings->getXmlValue ("audioDevice");
        const auto err = engine.getDeviceManager().initialise (0, 2, xml.get(), true);
        if (err.isNotEmpty())
            status = "Audio device: " + err;
    }

    // ---- header
    for (auto* b : { &undoButton, &redoButton, &playButton, &stopButton, &loopButton })
        addAndMakeVisible (b);
    for (auto* b : { &fileButton, &exportButton, &bypassButton, &metersButton, &settingsButton, &helpButton })
        addAndMakeVisible (b);
    if (plugin != nullptr)
    {
        // in the DAW: audio comes from the DAW browser (drag and drop) and goes back as a WAV clip
        fileButton.setVisible (false);
        exportButton.setVisible (false);
        addAndMakeVisible (dragWav);
        addAndMakeVisible (reRenderButton);
        reRenderButton.onClick = [this] { renderWav (WavRender::newTake); };
        autoRenderWav = settings->getBoolValue ("autoRenderWav", true);
        dragWav.onRenderRequest = [this] { renderWav (WavRender::now); };
        dragWav.onMenu = [this] { showDragWavMenu(); };
        dragWav.onDrag = [this] (bool started) { if (! started) updateDragWav(); };
        warpView.setEmptyHint ("Drag an audio file here (e.g. from the DAW browser)", "WAV  AIFF  FLAC  MP3  OGG");
    }

    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    fileButton.onClick = [this] { showFileMenu(); };
    fileButton.setTooltip ("Open audio or project, save project, batch processing");
    exportButton.onClick = [this] { exportDialog(); };
    exportButton.setTooltip ("Render the stretched / warped audio to a file (Ctrl+E)");
    playButton.onClick = [this] { togglePlay(); };
    stopButton.onClick = [this] { engine.stop(); };
    loopButton.onClick = [this] { loopOn = loopButton.getToggleState(); updateLoop(); setDirty (true); };

    bypassButton.setClickingTogglesState (true);
    bypassButton.setTooltip ("Play the original audio without stretching (B)");
    bypassButton.onClick = [this] { engine.setBypass (bypassButton.getToggleState()); };

    tempoKnob.setSkewForCentre (100.0);
    tempoKnob.slider().setTooltip ("Global tempo (double-click resets to 100 %)");
    tempoKnob.onChange = [this] (double) { setSpeedFromTempoKnob(); setDirty (true); };
    pitchKnob.slider().setTooltip ("Pitch shift in semitones (independent of tempo)");
    pitchKnob.onChange = [this] (double) { updateStretchParams(); updateKeyBox(); setDirty (true); };
    formantKnob.slider().setTooltip ("Formant shift in semitones");
    formantKnob.onChange = [this] (double) { updateStretchParams(); setDirty (true); };
    gainKnob.onChange = [this] (double v) { engine.setOutputGainDb ((float) v); setDirty (true); };
    gainKnob.slider().setTooltip ("Output gain");
    keepFormants.setTooltip ("Preserve formants when pitch shifting (natural voices)");
    keepFormants.onClick = [this] { updateStretchParams(); setDirty (true); };
    for (auto* c : std::initializer_list<juce::Component*> { &tempoKnob, &pitchKnob, &formantKnob, &gainKnob, &keepFormants,
                                                             &srcBpmBox, &targetBpmBox, &keyBox })
        addAndMakeVisible (c);

    srcBpmBox.onEdit = [this] (const juce::String& t)
    {
        const double b = parseNumber (t);
        if (b >= 20.0 && b <= 400.0) { setSourceBpm (b); setDirty (true); }
        updateBpmBoxes();
    };
    targetBpmBox.onEdit = [this] (const juce::String& t)
    {
        const double b = parseNumber (t);
        if (b >= 5.0 && sourceBpm > 0.0)
            tempoKnob.setValue (juce::jlimit (25.0, 400.0, 100.0 * b / sourceBpm));
        updateBpmBoxes();
    };
    keyBox.onClick = [this] { showKeyMenu(); };

    for (int i = 0; i < (int) EngineType::numEngines; ++i)
        engineBox.addItem (juce::String::fromUTF8 (engineName ((EngineType) i)), i + 1);
    engineBox.setTooltip ("Stretch algorithm: Pro = Rubber Band R3 (best quality), Transient = R3 short window "
                          "(drums), Classic = R2 (low CPU), Fast = Signalsmith Stretch");
    engineBox.onChange = [this]
    {
        engine.setEngineType ((EngineType) (engineBox.getSelectedId() - 1));
        settings->setValue ("engine", engineBox.getSelectedId());
        setDirty (true);
        repaint (footerArea);
    };
    engineBox.setSelectedId (juce::jlimit (1, (int) EngineType::numEngines, settings->getIntValue ("engine", 1)), juce::sendNotificationSync);
    addAndMakeVisible (engineBox);

    metersButton.setClickingTogglesState (true);
    metersButton.setToggleState (settings->getBoolValue ("meters", true), juce::dontSendNotification);
    metersButton.onClick = [this] { settings->setValue ("meters", metersButton.getToggleState()); resized(); };
    settingsButton.onClick = [this] { showSettings(); };
    settingsButton.setTooltip ("Audio device settings");
    helpButton.onClick = [this] { showHelp(); };
    helpButton.setTooltip ("Shortcuts and help");

    // ---- tool strip
    autoWarpSubdiv = juce::jlimit (1, 4, settings->getIntValue ("autoWarpSubdiv", 2));
    if (autoWarpSubdiv == 3) autoWarpSubdiv = 2;
    autoWarpStrength = juce::jlimit (0.25, 1.0, settings->getDoubleValue ("autoWarpStrength", 1.0));
    autoWarpButton.setTooltip ("Quantise: align every hit to the beat grid with one click (Q). Undo with Ctrl+Z.");
    autoWarpButton.onClick = [this] { autoWarp (autoWarpSubdiv, autoWarpStrength); };
    autoWarpOptions.setTooltip ("Auto-Warp grid and strength");
    autoWarpOptions.onClick = [this] { showAutoWarpMenu(); };

    clickToggle.setTooltip ("Metronome on the beat grid to check the warp (C). Not included in the export.");
    clickToggle.onClick = [this] { updateMetronome(); setDirty (true); };
    clickVolume.setSliderStyle (juce::Slider::LinearHorizontal);
    clickVolume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    clickVolume.setRange (-36.0, 0.0, 0.5);
    clickVolume.setValue (-12.0, juce::dontSendNotification);
    clickVolume.setDoubleClickReturnValue (true, -12.0);
    clickVolume.setPopupDisplayEnabled (true, true, this);
    clickVolume.setTextValueSuffix (" dB");
    clickVolume.setTooltip ("Metronome volume");
    clickVolume.setColour (juce::Slider::thumbColourId, Colours::accentBright);
    clickVolume.setColour (juce::Slider::trackColourId, Colours::accent);
    clickVolume.setColour (juce::Slider::backgroundColourId, Colours::valueBox);
    clickVolume.onValueChange = [this] { updateMetronome(); };
    clickVolume.onDragEnd = [this] { setDirty (true); };

    reverseToggle.setTooltip ("Reverse the whole recording (playback and export)");
    reverseToggle.onClick = [this] { setReversed (reverseToggle.getToggleState()); };
    trimButton.setTooltip ("Trim: drag the yellow flags at the bottom of the waveform, or use this menu");
    trimButton.onClick = [this] { showTrimMenu(); };
    fadeButton.setTooltip ("Fade in / out: drag the small squares at the top of the waveform, or use this menu");
    fadeButton.onClick = [this] { showFadeMenu(); };
    gridButton.setTooltip ("Beat grid: downbeat position, half / double tempo");
    gridButton.onClick = [this]
    {
        juce::PopupMenu m;
        const bool has = engine.hasSource();
        m.addItem (1, "Set downbeat (bar 1) at playhead", has);
        m.addItem (2, "Reset grid to detected", has && bpmDetected);
        m.addSeparator();
        m.addItem (3, "Half tempo  (" + juce::String (sourceBpm * 0.5, 2) + " BPM)", has && sourceBpm >= 40.0);
        m.addItem (4, "Double tempo  (" + juce::String (sourceBpm * 2.0, 2) + " BPM)", has && sourceBpm <= 200.0);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gridButton),
                         [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                         {
                             if (safe == nullptr || r == 0) return;
                             auto& s = *safe;
                             if (r == 1)
                             {
                                 const double bar = 4.0 * 60.0 / s.sourceBpm;
                                 const double w = s.warpMap.warpedAt (s.engine.getSourcePosition());
                                 s.setGridOffset (w - std::floor (w / bar) * bar);
                             }
                             if (r == 2) { s.gridOffset = s.analysis.firstBeat; s.setSourceBpm (s.analysis.bpm); }
                             if (r == 3) s.setSourceBpm (s.sourceBpm * 0.5);
                             if (r == 4) s.setSourceBpm (s.sourceBpm * 2.0);
                             s.setDirty (true);
                         });
    };
    for (auto* c : std::initializer_list<juce::Component*> { &autoWarpButton, &autoWarpOptions, &clickToggle, &clickVolume,
                                                             &reverseToggle, &trimButton, &fadeButton, &gridButton,
                                                             &halfBpmButton, &doubleBpmButton })
        addAndMakeVisible (c);
    halfBpmButton.setTooltip ("Half the source tempo (when the detected BPM is twice the felt tempo)");
    doubleBpmButton.setTooltip ("Double the source tempo (when the detected BPM is half the felt tempo)");
    halfBpmButton.onClick = [this]
    {
        if (engine.hasSource() && sourceBpm >= 40.0) { setSourceBpm (sourceBpm * 0.5); setDirty (true); }
    };
    doubleBpmButton.onClick = [this]
    {
        if (engine.hasSource() && sourceBpm <= 200.0) { setSourceBpm (sourceBpm * 2.0); setDirty (true); }
    };

    if (plugin != nullptr)
    {
        addAndMakeVisible (syncToggle);
        addAndMakeVisible (startBarButton);
        syncToggle.setTooltip ("Follow the DAW: tempo = DAW tempo, playback runs with the DAW transport (play, stop, jumps, loops)");
        syncToggle.onClick = [this] { setHostSync (syncToggle.getToggleState()); setDirty (true); };
        startBarButton.setTooltip ("Where the audio starts in the DAW: whenever the DAW starts (from the plugin's playhead), "
                                   "or at a fixed DAW bar (arrangement)");
        startBarButton.onClick = [this] { showStartMenu(); };
        settingsButton.setButtonText ("Plugin");
        settingsButton.onClick = [this] { showPluginMenu(); };
        setHostSync (true);
    }

    // ---- body
    warpView.onMarkersEdited = [this] (bool commit) { markersEdited (commit); };
    warpView.onSeek = [this] (double s) { engine.seekToSource (s); };
    warpView.onLoopChanged = [this] (double s0, double s1)
    {
        loopStartSrc = s0;
        loopEndSrc = s1;
        if (! loopOn && s1 > s0 + 0.01) { loopOn = true; loopButton.setToggleState (true, juce::dontSendNotification); }
        updateLoop();
        setDirty (true);
    };
    warpView.onEditChanged = [this] (const EditRegion& e, bool commit) { editRegionChanged (e, commit); };
    warpView.setSnap (settings->getBoolValue ("snap", true));
    warpView.onViewOptionsChanged = [this] { settings->setValue ("snap", warpView.getSnap()); };
    addAndMakeVisible (warpView);
    addAndMakeVisible (spectrum);
    addAndMakeVisible (meter);

    // shortcuts (Space, L, B...) must reach this component, never a focused button
    std::function<void (juce::Component&)> noFocus = [&] (juce::Component& c)
    {
        for (auto* child : c.getChildren())
        {
            if (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::ComboBox*> (child) != nullptr
                || dynamic_cast<juce::Slider*> (child) != nullptr)
            {
                child->setWantsKeyboardFocus (false);
                child->setMouseClickGrabsKeyboardFocus (false);
            }
            noFocus (*child);
        }
    };
    noFocus (*this);

    updateBpmBoxes();
    updateKeyBox();
    updateUndoButtons();
    updateMetronome();
    setWantsKeyboardFocus (true);

    const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const int screenW = display != nullptr ? display->userBounds.getWidth() : 1920;
    const int screenH = display != nullptr ? display->userBounds.getHeight() : 1080;
    setSize (juce::jlimit (1460, 1680, screenW - 40), juce::jlimit (640, 900, screenH - 60));
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    wavJob = nullptr;
    batchWindow = nullptr;
    loadGeneration.fetch_add (1);
    pool.removeAllJobs (true, 4000);
    saveSettings();
}

void MainComponent::saveSettings()
{
    if (plugin == nullptr)
        if (auto xml = engine.getDeviceManager().createStateXml())
            settings->setValue ("audioDevice", xml.get());
    settings->setValue ("autoWarpSubdiv", autoWarpSubdiv);
    settings->setValue ("autoWarpStrength", autoWarpStrength);
    settings->saveIfNeeded();
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (Colours::windowBg);

    // header
    auto header = getLocalBounds().removeFromTop (headerH);
    g.setColour (Colours::headerBg);
    g.fillRect (header);
    g.setColour (Colours::divider);
    g.fillRect (header.removeFromBottom (1));

    // logo: soft peak glyph + wordmark
    [&]
    {
        auto r = logoArea.toFloat();
        const float s = 24.0f;
        auto icon = juce::Rectangle<float> (s, s).withCentre ({ r.getX() + s * 0.5f + 2.0f, r.getCentreY() });
        juce::Path p;
        p.startNewSubPath (icon.getX(), icon.getBottom() - 3.0f);
        p.cubicTo (icon.getX() + s * 0.30f, icon.getBottom() - 3.0f, icon.getCentreX() - s * 0.16f, icon.getY() + 2.0f, icon.getCentreX(), icon.getY() + 2.0f);
        p.cubicTo (icon.getCentreX() + s * 0.16f, icon.getY() + 2.0f, icon.getRight() - s * 0.30f, icon.getBottom() - 3.0f, icon.getRight(), icon.getBottom() - 3.0f);
        g.setColour (Colours::accent);
        g.strokePath (p, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (Colours::accent.withAlpha (0.35f));
        g.fillRect (icon.getCentreX() - 0.75f, icon.getY() + 6.0f, 1.5f, s - 9.0f);

        if (compactLogo)
            return;
        auto text = r.withTrimmedLeft (s + 12.0f);
        g.setFont (Fonts::bold (19.0f));
        g.setColour (juce::Colours::white);
        const juce::String brand ("RE-100R");
        g.drawText (brand, text, juce::Justification::centredLeft);
        juce::GlyphArrangement ga;
        ga.addLineOfText (Fonts::bold (19.0f), brand, 0.0f, 0.0f);
        const float bw = ga.getBoundingBox (0, -1, true).getWidth();
        if (plugin != nullptr)
        {
            g.setColour (Colours::accent);
            g.setFont (Fonts::bold (12.0f));
            g.drawText ("VST3", text.withTrimmedLeft (bw + 7.0f), juce::Justification::centredLeft);
        }
    }();

    for (int x : separators)
        drawVerticalSeparator (g, x, 12, headerH - 12);

    // tool strip
    g.setColour (Colours::headerBg.darker (0.25f));
    g.fillRect (stripArea);
    g.setColour (Colours::divider);
    g.fillRect (stripArea.removeFromBottom (1));
    for (int x : stripSeparators)
        drawVerticalSeparator (g, x, stripArea.getY() + 9, stripArea.getBottom() - 8);
    if (engine.hasSource())
    {
        const double len = engine.getSourceLengthSeconds();
        juce::String info;
        if (edit.isTrimmed (len))
            info << "Trim " << formatTime (edit.trimStart) << " - " << formatTime (edit.endOr (len)) << "     ";
        if (edit.fadeIn > 0.0) info << "Fade in " << msText (edit.fadeIn) << "     ";
        if (edit.fadeOut > 0.0) info << "Fade out " << msText (edit.fadeOut) << "     ";
        if (reversed) info << "Reversed     ";
        info << "Grid " << juce::String (sourceBpm, 2) << " BPM, bar 1 at " << formatTime (gridOffset / speed);
        if (plugin != nullptr && hostSync)
            info << "     DAW " << (engine.getHostTempo() > 0.0 ? juce::String (engine.getHostTempo(), 2) + " BPM" : juce::String ("-"))
                 << (engine.isHostDriven() ? ", playing" : "");
        g.setFont (Fonts::regular (12.0f));
        g.setColour (Colours::textDim);
        g.drawText (info, stripInfoArea, juce::Justification::centredRight, true);
    }

    // footer
    auto f = footerArea;
    g.setColour (Colours::headerBg);
    g.fillRect (f);
    g.setColour (Colours::divider);
    g.fillRect (f.getX(), f.getY(), f.getWidth(), 1);

    g.setFont (Fonts::regular (12.0f));
    juce::String left;
    if (loading)
        left = "Loading " + currentFile.getFileName() + " ...";
    else if (engine.hasSource())
    {
        const double inLen = engine.getSourceLengthSeconds();
        const double outLen = warpMap.warpedLength() / speed;
        left << (projectFile.existsAsFile() ? projectFile.getFileName() + "  |  " : juce::String()) << currentFile.getFileName()
             << "    " << juce::String (engine.getSourceSampleRate() / 1000.0, 1) << " kHz  "
             << (engine.getSource().getNumChannels() > 1 ? "stereo" : "mono") << "    " << formatTime (inLen) << "  "
             << arrow() << "  " << formatTime (outLen) << "    "
             << engineShortName (engine.getEngineType()) << " engine";
        if (bpmDetected) left << "    detected " << juce::String (analysis.bpm, 2) << " BPM";
        if (analysis.key.isValid()) left << ", " << keyName (analysis.key);
    }
    else
        left = "No file loaded";
    if (status.isNotEmpty()) left << "    |    " << status;

    g.setColour (Colours::textDim);
    g.drawText (left, f.reduced (10, 0), juce::Justification::centredLeft);

    juce::String right;
    if (plugin == nullptr)
        right << "CPU " << juce::String ((int) std::round (engine.getCpuLoad() * 100.0f)) << " %    ";
    right << juce::String (engine.getDeviceSampleRate() / 1000.0, 1) << (plugin != nullptr ? " kHz (DAW)" : " kHz output");
    g.setColour (Colours::textFaint);
    g.drawText (right, f.reduced (10, 0), juce::Justification::centredRight);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (headerH).reduced (12, 0);
    footerArea = r.removeFromBottom (footerH);

    // the full header needs ~1570 px; on narrower windows the wordmark collapses to the icon
    compactLogo = header.getWidth() < 1575;

    separators.clear();
    const int btnH = 30;
    auto centreY = [&] (juce::Rectangle<int> a, int h) { return a.withSizeKeepingCentre (a.getWidth(), h); };
    auto take = [&] (int w) { return header.removeFromLeft (w); };
    auto gap = [&] (int w) { header.removeFromLeft (w); };
    auto sep = [&] { gap (8); separators.push_back (header.getX()); gap (9); };

    logoArea = take (compactLogo ? 34 : 176);
    gap (4);
    undoButton.setBounds (centreY (take (30), btnH));
    gap (4);
    redoButton.setBounds (centreY (take (30), btnH));
    sep();
    if (plugin != nullptr)
    {
        dragWav.setBounds (centreY (take (124), btnH));
        gap (4);
        reRenderButton.setBounds (centreY (take (30), btnH));
    }
    else
    {
        fileButton.setBounds (centreY (take (56), btnH));
        gap (6);
        exportButton.setBounds (centreY (take (68), btnH));
    }
    sep();
    playButton.setBounds (centreY (take (32), btnH));
    gap (4);
    stopButton.setBounds (centreY (take (32), btnH));
    gap (4);
    loopButton.setBounds (centreY (take (32), btnH));
    sep();
    bypassButton.setBounds (centreY (take (68), btnH));
    sep();

    const int knobH = 66;
    auto knobArea = [&] (int w) { return centreY (take (w), knobH); };
    tempoKnob.setBounds (knobArea (70));
    pitchKnob.setBounds (knobArea (70));
    formantKnob.setBounds (knobArea (70));
    {
        auto a = knobArea (60);
        keepFormants.setBounds (a.withSizeKeepingCentre (58, 24).withY (a.getY() + 24));
    }
    gap (2);
    gainKnob.setBounds (knobArea (70));
    sep();
    srcBpmBox.setBounds (centreY (take (74), 40));
    gap (6);
    targetBpmBox.setBounds (centreY (take (74), 40));
    gap (6);
    keyBox.setBounds (centreY (take (96), 40));
    sep();

    // right-hand group
    helpButton.setBounds (centreY (header.removeFromRight (30), btnH));
    header.removeFromRight (6);
    settingsButton.setBounds (centreY (header.removeFromRight (80), btnH));
    header.removeFromRight (6);
    metersButton.setBounds (centreY (header.removeFromRight (72), btnH));
    header.removeFromRight (12);
    engineBox.setBounds (centreY (header.withWidth (juce::jlimit (120, 200, header.getWidth())), btnH));

    // tool strip
    stripArea = r.removeFromTop (stripH);
    {
        auto s = stripArea.reduced (12, 0);
        stripSeparators.clear();
        const int h = 26;
        auto put = [&] (juce::Component& c, int w) { c.setBounds (s.removeFromLeft (w).withSizeKeepingCentre (w, h)); s.removeFromLeft (6); };
        auto ssep = [&] { s.removeFromLeft (6); stripSeparators.push_back (s.getX()); s.removeFromLeft (12); };
        put (autoWarpButton, 92);
        put (autoWarpOptions, 104);
        ssep();
        put (clickToggle, 76);
        put (clickVolume, 90);
        ssep();
        put (reverseToggle, 96);
        ssep();
        put (trimButton, 64);
        put (fadeButton, 68);
        put (gridButton, 60);
        put (halfBpmButton, 34);
        put (doubleBpmButton, 34);
        if (plugin != nullptr)
        {
            ssep();
            put (syncToggle, 92);
            put (startBarButton, 128);
        }
        stripInfoArea = s.withTrimmedLeft (12);
    }
    autoWarpOptions.setButtonText (subdivName (autoWarpSubdiv) + "  |  " + juce::String ((int) std::round (autoWarpStrength * 100.0)) + " %");

    // body
    if (metersButton.getToggleState())
    {
        meter.setVisible (true);
        meter.setBounds (r.removeFromRight (meterW));
    }
    else
        meter.setVisible (false);

    const int specH = juce::jlimit (140, 300, (int) (r.getHeight() * 0.30));
    spectrum.setBounds (r.removeFromBottom (specH));
    warpView.setBounds (r);
}

//==============================================================================
void MainComponent::timerCallback()
{
    if (plugin != nullptr)
        pluginTimer();

    if (auto* peer = getPeer(); peer != nullptr && peer->isFocused() && ! hasKeyboardFocus (true))
        grabKeyboardFocus();

    warpView.setPlayhead (engine.getSourcePosition(), engine.isPlaying());
    playButton.setIcon (engine.isPlaying() ? IconButton::Icon::pause : IconButton::Icon::play);

    const auto lv = engine.getAndResetPeaks();
    if (meter.isVisible())
        meter.setLevels (lv.inL, lv.inR, lv.outL, lv.outR);

    spectrum.setSampleRate (engine.getDeviceSampleRate());
    spectrum.update();

    static int counter = 0;
    if (++counter % 15 == 0)
        repaint (footerArea);
}

void MainComponent::togglePlay()
{
    if (engine.isPlaying()) engine.pause();
    else engine.play();
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    int code = k.getKeyCode();
    if (code >= 'a' && code <= 'z') code += 'A' - 'a';

    if (code == juce::KeyPress::spaceKey)              { togglePlay(); return true; }
    if (code == juce::KeyPress::returnKey)             { engine.stop(); return true; }
    if (code == juce::KeyPress::homeKey)               { engine.seekToSource (edit.trimStart); return true; }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) { warpView.deleteSelectedMarker(); return true; }

    if (mods.isCommandDown())
    {
        if (code == 'Z' && mods.isShiftDown()) { redo(); return true; }
        if (code == 'Z') { undo(); return true; }
        if (code == 'Y') { redo(); return true; }
        if (code == 'O') { openFileDialog(); return true; }
        if (code == 'S' && mods.isShiftDown()) { saveProjectAs(); return true; }
        if (code == 'S') { saveProject(); return true; }
        if (code == 'E') { if (plugin != nullptr) renderWav (WavRender::newTake); else exportDialog(); return true; }
        if (code == 'B') { showBatch(); return true; }
        return false;
    }

    const auto c = juce::CharacterFunctions::toUpperCase (k.getTextCharacter());
    if (c == 'L') { loopButton.triggerClick(); return true; }
    if (c == 'B') { bypassButton.triggerClick(); return true; }
    if (c == 'C') { clickToggle.triggerClick(); return true; }
    if (c == 'Q') { autoWarp (autoWarpSubdiv, autoWarpStrength); return true; }
    if (c == '0') { warpView.zoomToFit(); return true; }
    if (c == '+' || c == '=') { warpView.zoomBy (0.66, warpMap.warpedAt (engine.getSourcePosition()) / speed); return true; }
    if (c == '-') { warpView.zoomBy (1.5, warpMap.warpedAt (engine.getSourcePosition()) / speed); return true; }
    return false;
}

//==============================================================================
bool MainComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (dragWav.isDragging())
        return false;   // our own rendered WAV on its way to the DAW
    for (auto& f : files)
    {
        const juce::File file (f);
        if (file.hasFileExtension (ProjectState::fileExtension)
            || engine.getFormatManager().findFormatForFileExtension (file.getFileExtension()) != nullptr)
            return true;
    }
    return false;
}

void MainComponent::filesDropped (const juce::StringArray& files, int, int)
{
    juce::Array<juce::File> audio;
    for (auto& f : files)
    {
        const juce::File file (f);
        if (file.hasFileExtension (ProjectState::fileExtension)) { openFile (file); return; }
        if (engine.getFormatManager().findFormatForFileExtension (file.getFileExtension()) != nullptr) audio.add (file);
    }
    if (audio.size() == 1)
        openFile (audio[0]);
    else if (audio.size() > 1)
    {
        // several files: that is a batch job
        showBatch();
        if (batchWindow != nullptr) batchWindow->getContent().addFiles (audio);
    }
}

void MainComponent::showFileMenu()
{
    const bool has = engine.hasSource() && ! loading;
    juce::PopupMenu m;
    m.addItem (1, "Open audio or project...", true, false);
    m.addSeparator();
    m.addItem (2, "Save project", has);
    m.addItem (3, "Save project as...", has);
    m.addSeparator();
    m.addItem (4, "Export audio...", has);
    m.addItem (5, "Batch processing...");

    // recent projects
    juce::RecentlyOpenedFilesList recent;
    recent.restoreFromString (settings->getValue ("recent"));
    recent.removeNonExistentFiles();
    if (recent.getNumFiles() > 0)
    {
        juce::PopupMenu sub;
        recent.createPopupMenuItems (sub, 100, false, true);
        m.addSeparator();
        m.addSubMenu ("Recent", sub);
    }

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fileButton),
                     [safe = juce::Component::SafePointer<MainComponent> (this), recent] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         switch (r)
                         {
                             case 1: safe->openFileDialog(); break;
                             case 2: safe->saveProject(); break;
                             case 3: safe->saveProjectAs(); break;
                             case 4: safe->exportDialog(); break;
                             case 5: safe->showBatch(); break;
                             default:
                                 if (r >= 100) safe->openFile (recent.getFile (r - 100));
                                 break;
                         }
                     });
}

void MainComponent::openFileDialog()
{
    const auto dir = juce::File (settings->getValue ("lastDir", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getFullPathName()));
    auto chooser = std::make_shared<juce::FileChooser> ("Open audio file or RE-100R project", dir,
                                                        engine.getFormatManager().getWildcardForAllFormats() + ";*" + ProjectState::fileExtension);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile()) openFile (f);
                          });
}

void MainComponent::openFile (const juce::File& file)
{
    confirmDiscard ([safe = juce::Component::SafePointer<MainComponent> (this), file]
    {
        if (safe == nullptr) return;
        if (file.hasFileExtension (ProjectState::fileExtension))
            safe->loadProject (file);
        else
        {
            safe->projectFile = juce::File();
            safe->loadAudio (file, std::nullopt);
        }
    });
}

void MainComponent::loadProject (const juce::File& file)
{
    ProjectState st;
    const auto err = st.fromJson (file.loadFileAsString(), file);
    if (err.isNotEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Cannot open project", err);
        return;
    }

    juce::RecentlyOpenedFilesList recent;
    recent.restoreFromString (settings->getValue ("recent"));
    recent.addFile (file);
    settings->setValue ("recent", recent.toString());
    openProjectState (st, file);
}

void MainComponent::openProjectState (const ProjectState& state, const juce::File& file)
{
    ProjectState st = state;
    if (st.audioFile.existsAsFile())
    {
        projectFile = file;
        loadAudio (st.audioFile, st);
        return;
    }
    if (st.audioFile == juce::File())
        return;

    // the audio has been moved: let the user find it
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Audio file not found",
        (file != juce::File() ? "The project refers to\n" : "This RE-100R instance uses\n")
            + st.audioFile.getFullPathName() + "\nwhich does not exist any more.\n\nLocate the audio file?",
        "Locate...", "Cancel", this,
        juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), st, file] (int r)
        {
            if (safe == nullptr || r != 1) return;
            const auto dir = file != juce::File() ? file.getParentDirectory() : st.audioFile.getParentDirectory();
            auto chooser = std::make_shared<juce::FileChooser> ("Locate " + st.audioFile.getFileName(), dir,
                                                                safe->engine.getFormatManager().getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe, chooser, st, file] (const juce::FileChooser& fc) mutable
                                  {
                                      if (safe == nullptr || ! fc.getResult().existsAsFile()) return;
                                      st.audioFile = fc.getResult();
                                      safe->projectFile = file;
                                      safe->loadAudio (st.audioFile, st);
                                  });
        }));
}

void MainComponent::loadAudio (const juce::File& file, std::optional<ProjectState> state)
{
    const int gen = loadGeneration.fetch_add (1) + 1;
    engine.pause();
    loading = true;
    stateBeingLoaded = state;
    currentFile = file;
    status.clear();
    settings->setValue ("lastDir", file.getParentDirectory().getFullPathName());
    updateTitle();
    repaint();

    juce::Component::SafePointer<MainComponent> safe (this);
    auto* fm = &engine.getFormatManager();
    const bool reverseAudio = state.has_value() && state->reversed;

    pool.addJob ([safe, fm, file, gen, reverseAudio, state, this]
    {
        auto buffer = std::make_shared<juce::AudioBuffer<float>>();
        double sr = 0.0;
        juce::String error;
        const bool ok = AudioEngine::decodeFile (*fm, file, *buffer, sr, error);
        auto result = std::make_shared<AnalysisResult>();
        if (ok && loadGeneration.load() == gen)
        {
            if (reverseAudio)
                for (int ch = 0; ch < buffer->getNumChannels(); ++ch)
                    buffer->reverse (ch, 0, buffer->getNumSamples());
            *result = analyseAudio (*buffer, sr);
        }

        juce::MessageManager::callAsync ([safe, buffer, result, sr, ok, error, gen, state, reverseAudio]
        {
            if (safe == nullptr || safe->loadGeneration.load() != gen) return;
            auto& self = *safe;
            self.loading = false;
            self.stateBeingLoaded.reset();
            if (! ok)
            {
                self.status = error;
                self.projectFile = juce::File();
                self.repaint();
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Cannot open file", error);
                return;
            }

            self.restoredJson.clear();
            self.engine.setSource (std::move (*buffer), sr);
            self.peaks.build (self.engine.getSource());
            self.analysis = *result;

            // fresh session defaults
            self.applyingState = true;
            self.warpMap.clear();
            self.warpMap.setSourceLength (self.engine.getSourceLengthSeconds());
            self.loopOn = false;
            self.loopButton.setToggleState (false, juce::dontSendNotification);
            self.loopStartSrc = self.loopEndSrc = 0.0;
            self.updateLoop();
            self.engine.setWarpMap (self.warpMap);
            self.edit = EditRegion();
            self.engine.setEditRegion (self.edit);
            self.warpView.setEditRegion (self.edit);
            self.reversed = reverseAudio;
            self.reverseToggle.setToggleState (reverseAudio, juce::dontSendNotification);
            self.keyOverride = MusicalKey();

            self.bpmDetected = self.analysis.bpm > 0.0;
            self.gridOffset = self.bpmDetected ? self.analysis.firstBeat : 0.0;
            self.warpView.setAnalysis (&self.analysis);
            self.warpView.setSource (sr, self.engine.getSource().getNumSamples());
            self.setSourceBpm (self.bpmDetected ? self.analysis.bpm : 120.0);
            self.applyingState = false;

            if (state.has_value())
                self.applyProjectState (*state);

            self.resetUndo();
            self.warpView.zoomToFit();
            self.updateKeyBox();
            self.dirty = false;
            self.updateTitle();
            self.resized();
            self.repaint();
        });
    });
}

void MainComponent::applyProjectState (const ProjectState& st)
{
    const juce::ScopedValueSetter<bool> svs (applyingState, true);

    engineBox.setSelectedId ((int) st.engine + 1, juce::sendNotificationSync);
    gridOffset = st.gridOffset;
    setSourceBpm (st.sourceBpm);
    tempoKnob.setValue (st.tempoPercent);
    pitchKnob.setValue (st.pitch);
    formantKnob.setValue (st.formant);
    gainKnob.setValue (st.gainDb);
    keepFormants.setToggleState (st.keepFormants, juce::dontSendNotification);
    updateStretchParams();
    engine.setOutputGainDb ((float) st.gainDb);

    warpMap.setMarkers (st.markers);
    engine.setWarpMap (warpMap);

    loopOn = st.loopOn;
    loopStartSrc = st.loopStart;
    loopEndSrc = st.loopEnd;
    loopButton.setToggleState (loopOn, juce::dontSendNotification);
    updateLoop();

    edit = st.edit;
    engine.setEditRegion (edit);
    warpView.setEditRegion (edit);

    clickToggle.setToggleState (st.clickOn, juce::dontSendNotification);
    clickVolume.setValue (st.clickVolumeDb, juce::dontSendNotification);
    updateMetronome();
    warpView.setSnap (st.snap);
    keyOverride = st.sourceKey.isNotEmpty() ? parseKey (st.sourceKey) : MusicalKey();
    if (plugin != nullptr)
    {
        startBar = st.startBar;
        startOnPlay = st.startOnPlay;
        setHostSync (st.hostSync);
    }
    engine.seekToSource (edit.trimStart);
    updateKeyBox();
}

ProjectState MainComponent::captureProjectState() const
{
    ProjectState st;
    st.audioFile = currentFile;
    st.engine = engine.getEngineType();
    st.tempoPercent = tempoKnob.getValue();
    st.sourceBpm = sourceBpm;
    st.gridOffset = gridOffset;
    st.pitch = pitchKnob.getValue();
    st.formant = formantKnob.getValue();
    st.gainDb = gainKnob.getValue();
    st.keepFormants = keepFormants.getToggleState();
    st.markers = warpMap.getMarkers();
    st.loopOn = loopOn;
    st.loopStart = loopStartSrc;
    st.loopEnd = loopEndSrc;
    st.edit = edit;
    st.reversed = reversed;
    st.clickOn = clickToggle.getToggleState();
    st.clickVolumeDb = clickVolume.getValue();
    st.snap = warpView.getSnap();
    st.sourceKey = keyOverride.isValid() ? keyName (keyOverride) : juce::String();
    st.hostSync = hostSync;
    st.startBar = startBar;
    st.startOnPlay = startOnPlay;
    return st;
}

bool MainComponent::writeProject (const juce::File& file)
{
    const auto st = captureProjectState();
    if (! file.replaceWithText (st.toJson (file)))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save failed",
                                                "Cannot write " + file.getFullPathName());
        return false;
    }
    projectFile = file;
    juce::RecentlyOpenedFilesList recent;
    recent.restoreFromString (settings->getValue ("recent"));
    recent.addFile (file);
    settings->setValue ("recent", recent.toString());
    settings->setValue ("lastDir", file.getParentDirectory().getFullPathName());
    status = "Saved " + file.getFileName();
    dirty = false;
    updateTitle();
    repaint();
    return true;
}

void MainComponent::saveProject (std::function<void (bool)> done)
{
    if (! engine.hasSource() || loading) { if (done) done (false); return; }
    if (projectFile != juce::File())
    {
        const bool ok = writeProject (projectFile);
        if (done) done (ok);
        return;
    }
    saveProjectAs (std::move (done));
}

void MainComponent::saveProjectAs (std::function<void (bool)> done)
{
    if (! engine.hasSource() || loading) { if (done) done (false); return; }
    const auto suggested = projectFile != juce::File() ? projectFile
                                                       : currentFile.withFileExtension (ProjectState::fileExtension);
    auto chooser = std::make_shared<juce::FileChooser> ("Save RE-100R project", suggested, juce::String ("*") + ProjectState::fileExtension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe = juce::Component::SafePointer<MainComponent> (this), chooser, done] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr) return;
                              auto f = fc.getResult();
                              if (f == juce::File()) { if (done) done (false); return; }
                              if (! f.hasFileExtension (ProjectState::fileExtension)) f = f.withFileExtension (ProjectState::fileExtension);
                              const bool ok = safe->writeProject (f);
                              if (done) done (ok);
                          });
}

void MainComponent::confirmDiscard (std::function<void()> then)
{
    // in the plugin the session lives in the DAW project
    if (! dirty || ! engine.hasSource() || plugin != nullptr)
    {
        then();
        return;
    }
    const auto name = projectFile != juce::File() ? projectFile.getFileName() : currentFile.getFileName();
    juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Unsaved changes",
        "Save the changes to " + name + " as a project?", "Save", "Don't save", "Cancel", this,
        juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), then] (int r)
        {
            if (safe == nullptr || r == 0) return;
            if (r == 2) { then(); return; }
            safe->saveProject ([then] (bool ok) { if (ok) then(); });
        }));
}

void MainComponent::requestQuit()
{
    confirmDiscard ([] { juce::JUCEApplication::getInstance()->quit(); });
}

void MainComponent::setDirty (bool d)
{
    if (applyingState || loading || ! engine.hasSource() || dirty == d) return;
    dirty = d;
    updateTitle();
}

void MainComponent::updateTitle()
{
    juce::String name;
    if (projectFile != juce::File()) name = projectFile.getFileNameWithoutExtension();
    else if (currentFile != juce::File()) name = currentFile.getFileName();
    const auto title = name.isEmpty() ? juce::String ("RE-100R")
                                      : name + (dirty ? " *" : "") + "  -  RE-100R";
    if (onTitleChanged) onTitleChanged (title);
}

void MainComponent::showBatch()
{
    if (batchWindow == nullptr)
    {
        batchWindow = std::make_unique<BatchWindow> (engine.getFormatManager(), *settings);
        batchWindow->centreAroundComponent (this, batchWindow->getWidth(), batchWindow->getHeight());
    }
    batchWindow->getContent().setDefaults (engine.hasSource() ? sourceBpm * speed : 0.0, engine.getEngineType());
    batchWindow->setVisible (true);
    batchWindow->toFront (true);
}

//==============================================================================
void MainComponent::markersEdited (bool commit)
{
    engine.setWarpMap (warpMap);
    if (commit)
    {
        pushUndo();
        setDirty (true);
        repaint (footerArea);
    }
}

void MainComponent::pushUndo()
{
    if (warpMap.getMarkers() == lastCommitted) return;
    undoStack.push_back (lastCommitted);
    if (undoStack.size() > 200) undoStack.erase (undoStack.begin());
    redoStack.clear();
    lastCommitted = warpMap.getMarkers();
    updateUndoButtons();
}

void MainComponent::resetUndo()
{
    undoStack.clear();
    redoStack.clear();
    lastCommitted = warpMap.getMarkers();
    updateUndoButtons();
}

void MainComponent::undo()
{
    if (undoStack.empty()) return;
    redoStack.push_back (warpMap.getMarkers());
    warpMap.setMarkers (undoStack.back());
    undoStack.pop_back();
    lastCommitted = warpMap.getMarkers();
    engine.setWarpMap (warpMap);
    warpView.repaint();
    updateUndoButtons();
    setDirty (true);
}

void MainComponent::redo()
{
    if (redoStack.empty()) return;
    undoStack.push_back (warpMap.getMarkers());
    warpMap.setMarkers (redoStack.back());
    redoStack.pop_back();
    lastCommitted = warpMap.getMarkers();
    engine.setWarpMap (warpMap);
    warpView.repaint();
    updateUndoButtons();
    setDirty (true);
}

void MainComponent::updateUndoButtons()
{
    undoButton.setEnabled (! undoStack.empty());
    redoButton.setEnabled (! redoStack.empty());
}

//==============================================================================
void MainComponent::autoWarp (int subdivisions, double strength)
{
    if (! engine.hasSource() || loading) return;
    if (analysis.transients.empty())
    {
        status = "Auto-Warp: no transients found";
        repaint (footerArea);
        return;
    }

    const auto markers = re100r::autoWarp (analysis, sourceBpm, gridOffset, engine.getSourceLengthSeconds(),
                                         subdivisions, strength);
    if (markers.empty())
    {
        status = "Auto-Warp: no hits close to the grid - check SOURCE BPM and the downbeat (Grid menu)";
        repaint (footerArea);
        return;
    }

    warpMap.setMarkers (markers);
    warpView.repaint();
    markersEdited (true);
    status = "Auto-Warp: " + juce::String ((int) markers.size()) + " hits quantised to " + subdivName (subdivisions)
             + (strength < 0.999 ? " at " + juce::String ((int) std::round (strength * 100.0)) + " %" : juce::String())
             + "  (Ctrl+Z to undo)";
    repaint (footerArea);
}

void MainComponent::showAutoWarpMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Grid");
    for (int s : { 1, 2, 4 })
        m.addItem (s, subdivName (s) + (s == 1 ? "  (beats)" : s == 2 ? "  (eighths)" : "  (sixteenths)"), true, autoWarpSubdiv == s);
    m.addSectionHeader ("Strength");
    for (int p : { 25, 50, 75, 100 })
        m.addItem (100 + p, juce::String (p) + " %" + (p < 100 ? "  (keeps some groove)" : ""), true,
                   (int) std::round (autoWarpStrength * 100.0) == p);
    m.addSeparator();
    m.addItem (300, "Remove all warp markers", warpMap.size() > 0);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&autoWarpOptions),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& s = *safe;
                         if (r == 300) { s.warpView.clearMarkers(); return; }
                         if (r < 100) s.autoWarpSubdiv = r;
                         else s.autoWarpStrength = (r - 100) / 100.0;
                         s.saveSettings();
                         s.resized();
                         // re-apply right away if the current markers came from Auto-Warp
                         if (s.warpMap.size() > 0) s.autoWarp (s.autoWarpSubdiv, s.autoWarpStrength);
                     });
}

void MainComponent::showTrimMenu()
{
    const bool has = engine.hasSource() && ! loading;
    const double len = engine.getSourceLengthSeconds();
    juce::PopupMenu m;
    m.addItem (1, "Trim to loop region", has && loopEndSrc > loopStartSrc + 0.05);
    m.addItem (2, "Trim start at playhead", has);
    m.addItem (3, "Trim end at playhead", has);
    m.addSeparator();
    m.addItem (4, "Reset trim", has && edit.isTrimmed (len));
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&trimButton),
                     [safe = juce::Component::SafePointer<MainComponent> (this), len] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& s = *safe;
                         auto e = s.edit;
                         const double pos = s.engine.getSourcePosition();
                         if (r == 1) { e.trimStart = s.loopStartSrc; e.trimEnd = s.loopEndSrc >= len - 1.0e-4 ? -1.0 : s.loopEndSrc; }
                         if (r == 2 && pos < e.endOr (len) - 0.05) e.trimStart = pos;
                         if (r == 3 && pos > e.trimStart + 0.05) e.trimEnd = pos;
                         if (r == 4) { e.trimStart = 0.0; e.trimEnd = -1.0; }
                         s.warpView.setEditRegion (e);
                         s.editRegionChanged (e, true);
                     });
}

void MainComponent::showFadeMenu()
{
    const bool has = engine.hasSource() && ! loading;
    static const double lengths[] = { 0.005, 0.01, 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0 };
    juce::PopupMenu in, out;
    in.addItem (1, "Off", has, edit.fadeIn <= 0.0);
    out.addItem (101, "Off", has, edit.fadeOut <= 0.0);
    for (int i = 0; i < (int) std::size (lengths); ++i)
    {
        in.addItem (10 + i, msText (lengths[i]), has, std::abs (edit.fadeIn - lengths[i]) < 1.0e-6);
        out.addItem (110 + i, msText (lengths[i]), has, std::abs (edit.fadeOut - lengths[i]) < 1.0e-6);
    }
    juce::PopupMenu m;
    m.addSubMenu ("Fade in", in, has);
    m.addSubMenu ("Fade out", out, has);
    m.addSeparator();
    m.addItem (200, "Remove fades", has && (edit.fadeIn > 0.0 || edit.fadeOut > 0.0));
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fadeButton),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& s = *safe;
                         auto e = s.edit;
                         if (r == 1) e.fadeIn = 0.0;
                         if (r == 101) e.fadeOut = 0.0;
                         if (r >= 10 && r < 100) e.fadeIn = lengths[r - 10];
                         if (r >= 110 && r < 200) e.fadeOut = lengths[r - 110];
                         if (r == 200) e.fadeIn = e.fadeOut = 0.0;
                         s.warpView.setEditRegion (e);
                         s.editRegionChanged (e, true);
                     });
}

void MainComponent::editRegionChanged (const EditRegion& e, bool commit)
{
    edit = e;
    engine.setEditRegion (edit);
    if (commit) setDirty (true);
    repaint (stripArea);
}

void MainComponent::setGridOffset (double off)
{
    gridOffset = off;
    setSourceBpm (sourceBpm);
}

void MainComponent::setReversed (bool shouldReverse)
{
    if (! engine.hasSource() || loading || shouldReverse == reversed)
    {
        reverseToggle.setToggleState (reversed, juce::dontSendNotification);
        return;
    }

    // mirror everything that is anchored to the audio so the edit stays the same, just backwards
    const double L = engine.getSourceLengthSeconds();
    const double W = warpMap.warpedLength();
    std::vector<WarpMarker> mirrored;
    const auto& orig = warpMap.getMarkers();
    for (const auto& m : orig)
        mirrored.push_back ({ L - m.src, W - m.warped });
    // the implicit (0,0) anchor becomes the end point (L, W). Markers must lie inside the file, so the anchor
    // goes 1 ms before the end on the same slope (the last millisecond then plays 1:1).
    if (! orig.empty())
    {
        const double k = orig.front().warped / juce::jmax (1.0e-9, orig.front().src);
        const double eps = 0.001;
        mirrored.push_back ({ L - eps, W - eps * k });
    }
    std::sort (mirrored.begin(), mirrored.end(), [] (auto& a, auto& b) { return a.src < b.src; });
    // drop markers that sit on a straight line (e.g. anchors left over from reversing twice)
    for (size_t i = 0; i < mirrored.size();)
    {
        const WarpMarker prev = i > 0 ? mirrored[i - 1] : WarpMarker { 0.0, 0.0 };
        const WarpMarker next = i + 1 < mirrored.size() ? mirrored[i + 1]
                                                        : WarpMarker { L, mirrored[i].warped + (L - mirrored[i].src) };
        const double k1 = (mirrored[i].warped - prev.warped) / juce::jmax (1.0e-9, mirrored[i].src - prev.src);
        const double k2 = (next.warped - mirrored[i].warped) / juce::jmax (1.0e-9, next.src - mirrored[i].src);
        if (std::abs (k1 - k2) < 1.0e-3 * std::max (k1, k2)) mirrored.erase (mirrored.begin() + (long) i);
        else ++i;
    }

    EditRegion e;
    e.trimStart = L - edit.endOr (L);
    e.trimEnd = edit.trimStart > 0.0 ? L - edit.trimStart : -1.0;
    if (e.trimStart < 1.0e-6) e.trimStart = 0.0;
    e.fadeIn = edit.fadeOut;
    e.fadeOut = edit.fadeIn;

    const double ls = loopEndSrc > loopStartSrc ? L - loopEndSrc : 0.0;
    const double le = loopEndSrc > loopStartSrc ? L - loopStartSrc : 0.0;
    const double beat = 60.0 / juce::jmax (1.0, sourceBpm);
    const double bar = 4.0 * beat;
    // the last bar line before W becomes bar 1 of the reversed audio
    const double lastBar = gridOffset + std::floor ((W - gridOffset) / bar) * bar;
    double newOffset = W - lastBar;
    newOffset -= std::floor (newOffset / bar) * bar;
    const double newPos = L - engine.getSourcePosition();

    auto buffer = std::make_shared<juce::AudioBuffer<float>> (engine.getSource());
    const double sr = engine.getSourceSampleRate();
    const int gen = loadGeneration.fetch_add (1) + 1;
    loading = true;
    engine.pause();
    repaint();

    juce::Component::SafePointer<MainComponent> safe (this);
    pool.addJob ([safe, buffer, sr, gen, shouldReverse, mirrored, e, ls, le, newOffset, newPos, this]
    {
        for (int ch = 0; ch < buffer->getNumChannels(); ++ch)
            buffer->reverse (ch, 0, buffer->getNumSamples());
        auto result = std::make_shared<AnalysisResult> (analyseAudio (*buffer, sr));
        if (loadGeneration.load() != gen) return;

        juce::MessageManager::callAsync ([safe, buffer, result, sr, gen, shouldReverse, mirrored, e, ls, le, newOffset, newPos]
        {
            if (safe == nullptr || safe->loadGeneration.load() != gen) return;
            auto& s = *safe;
            s.loading = false;
            s.engine.setSource (std::move (*buffer), sr);
            s.peaks.build (s.engine.getSource());
            s.analysis = *result;
            s.analysis.key = s.analysis.key.isValid() ? s.analysis.key : MusicalKey();
            s.warpView.setAnalysis (&s.analysis);
            s.warpView.setSource (sr, s.engine.getSource().getNumSamples());

            s.reversed = shouldReverse;
            s.reverseToggle.setToggleState (shouldReverse, juce::dontSendNotification);
            s.warpMap.setMarkers (mirrored);
            s.engine.setWarpMap (s.warpMap);
            s.edit = e;
            s.engine.setEditRegion (e);
            s.warpView.setEditRegion (e);
            s.loopStartSrc = ls;
            s.loopEndSrc = le;
            s.updateLoop();
            s.setGridOffset (newOffset);
            s.engine.seekToSource (newPos);
            s.resetUndo();
            s.updateKeyBox();
            s.dirty = false;   // force the title refresh below
            s.setDirty (true);
            s.status = shouldReverse ? "Reversed" : "Normal direction";
            s.repaint();
        });
    });
}

//==============================================================================
MusicalKey MainComponent::sourceKey() const
{
    return keyOverride.isValid() ? keyOverride : analysis.key;
}

void MainComponent::updateKeyBox()
{
    const auto k = sourceKey();
    if (! engine.hasSource() || ! k.isValid())
    {
        keyBox.setText (engine.hasSource() && ! loading ? "?" : "-");
        keyBox.setHighlighted (false);
        return;
    }
    const double p = pitchKnob.getValue();
    const int semis = (int) std::round (p);
    juce::String t = keyName (k, true);
    if (semis != 0)
        t << " " << arrow() << " " << keyName (transposeKey (k, semis), true);
    if (std::abs (p - semis) > 0.05) t << "*";
    keyBox.setText (t);
    keyBox.setHighlighted (semis != 0);
}

void MainComponent::showKeyMenu()
{
    if (! engine.hasSource() || loading) return;
    const auto k = sourceKey();
    const int semis = (int) std::round (pitchKnob.getValue());

    juce::PopupMenu m;
    if (analysis.key.isValid())
        m.addSectionHeader ("Detected: " + keyName (analysis.key) + "   (confidence "
                            + juce::String ((int) std::round (juce::jlimit (0.0f, 1.0f, analysis.key.confidence) * 100.0f)) + " %)");
    else
        m.addSectionHeader ("Key could not be detected - set it below");
    if (keyOverride.isValid())
        m.addSectionHeader ("Source key set manually: " + keyName (keyOverride));

    m.addItem (1, "Original key (no pitch shift)", k.isValid(), semis == 0);
    m.addSeparator();
    juce::PopupMenu transpose;
    addKeyItems (transpose, keyIdBase, k.isValid() ? transposeKey (k, semis) : MusicalKey(), k.isValid());
    m.addSubMenu ("Transpose to", transpose, k.isValid());

    juce::PopupMenu source;
    source.addItem (sourceKeyIdBase - 1, "Auto (detected)", analysis.key.isValid(), ! keyOverride.isValid());
    source.addSeparator();
    addKeyItems (source, sourceKeyIdBase, keyOverride, true);
    m.addSubMenu ("Source key is...", source);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&keyBox),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& s = *safe;
                         if (r == 1) s.pitchKnob.setValue (0.0);
                         else if (r >= keyIdBase && r < keyIdBase + 24)
                         {
                             const MusicalKey target { (r - keyIdBase) % 12, (r - keyIdBase) >= 12, 1.0f };
                             s.pitchKnob.setValue (keyShiftSemitones (s.sourceKey(), target));
                         }
                         else if (r == sourceKeyIdBase - 1) { s.keyOverride = MusicalKey(); s.setDirty (true); }
                         else if (r >= sourceKeyIdBase && r < sourceKeyIdBase + 24)
                         {
                             s.keyOverride = MusicalKey { (r - sourceKeyIdBase) % 12, (r - sourceKeyIdBase) >= 12, 1.0f };
                             s.setDirty (true);
                         }
                         s.updateKeyBox();
                     });
}

//==============================================================================
void MainComponent::setSourceBpm (double bpm)
{
    sourceBpm = bpm;
    warpView.setGrid (bpm, gridOffset);
    engine.setGrid (bpm, gridOffset);
    updateBpmBoxes();
    repaint (stripArea);
}

void MainComponent::setSpeedFromTempoKnob()
{
    speed = tempoKnob.getValue() / 100.0;
    engine.setSpeed (speed);
    warpView.setSpeed (speed);
    updateBpmBoxes();
    repaint (footerArea);
    repaint (stripArea);
}

void MainComponent::updateBpmBoxes()
{
    srcBpmBox.setText (juce::String (sourceBpm, 2));
    targetBpmBox.setText (juce::String (sourceBpm * speed, 2));
}

void MainComponent::updateStretchParams()
{
    StretchParams p;
    p.pitchSemitones = (float) pitchKnob.getValue();
    p.formantSemitones = (float) formantKnob.getValue();
    p.preserveFormants = keepFormants.getToggleState();
    engine.setParams (p);
}

void MainComponent::updateLoop()
{
    engine.setLoop (loopOn, loopStartSrc, loopEndSrc);
    warpView.setLoop (loopOn, loopStartSrc, loopEndSrc);
}

void MainComponent::updateMetronome()
{
    engine.setMetronome (clickToggle.getToggleState(), (float) clickVolume.getValue());
    clickVolume.setAlpha (clickToggle.getToggleState() ? 1.0f : 0.45f);
}

//==============================================================================
void MainComponent::exportDialog()
{
    if (! engine.hasSource() || loading)
        return;

    juce::PopupMenu m;
    m.addSectionHeader ("Export format");
    for (int f = 1; f <= 5; ++f)
        m.addItem (f, exportFormatName ((ExportFormat) f));
    m.addSeparator();
    m.addItem (10, "Normalise to -0.3 dBFS", true, normaliseExport);
    if (edit != EditRegion() || reversed)
    {
        juce::String what;
        if (edit.isTrimmed (engine.getSourceLengthSeconds())) what << "trim, ";
        if (edit.fadeIn > 0.0 || edit.fadeOut > 0.0) what << "fades, ";
        if (reversed) what << "reverse, ";
        if (what.isNotEmpty())
            m.addSectionHeader ("Includes " + what.dropLastCharacters (2));
    }

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&exportButton),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         if (r == 10)
                         {
                             safe->normaliseExport = ! safe->normaliseExport;
                             safe->exportDialog();
                             return;
                         }

                         const auto format = (ExportFormat) r;
                         const auto ext = exportFormatExtension (format);
                         const auto name = safe->exportBaseName();
                         const auto dir = safe->projectFile != juce::File() ? safe->projectFile.getParentDirectory()
                                                                            : safe->currentFile.getParentDirectory();
                         auto chooser = std::make_shared<juce::FileChooser> ("Export audio", dir.getChildFile (name + ext), "*" + ext);
                         chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                               [safe, chooser, format, ext] (const juce::FileChooser& fc)
                                               {
                                                   auto f = fc.getResult();
                                                   if (safe == nullptr || f == juce::File()) return;
                                                   if (! f.hasFileExtension (ext)) f = f.withFileExtension (ext);
                                                   safe->startExport (f, format);
                                               });
                     });
}

juce::String MainComponent::exportBaseName() const
{
    juce::String name = currentFile.getFileNameWithoutExtension()
                        + "_" + juce::String (sourceBpm * speed, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + "bpm";
    const int semis = (int) std::round (pitchKnob.getValue());
    if (semis != 0 && sourceKey().isValid())
        name << "_" << keyName (transposeKey (sourceKey(), semis), true).replace ("#", "s");
    if (reversed) name << "_rev";
    return name;
}

RenderSettings MainComponent::currentRenderSettings() const
{
    RenderSettings rs;
    rs.engine = engine.getEngineType();
    rs.params.pitchSemitones = (float) pitchKnob.getValue();
    rs.params.formantSemitones = (float) formantKnob.getValue();
    rs.params.preserveFormants = keepFormants.getToggleState();
    rs.speed = speed;
    rs.markers = warpMap.getMarkers();
    rs.gainDb = gainKnob.getValue();
    rs.normalise = normaliseExport;
    rs.edit = edit;
    return rs;
}

void MainComponent::startExport (const juce::File& file, ExportFormat format)
{
    engine.pause();
    auto* job = new ExportJob (engine.getSource(), engine.getSourceSampleRate(), currentRenderSettings(), file, format);
    job->launchThread();
}

//==============================================================================
void MainComponent::showSettings()
{
    auto* selector = new juce::AudioDeviceSelectorComponent (engine.getDeviceManager(), 0, 0, 2, 2, false, false, true, false);
    selector->setSize (560, 420);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (selector);
    o.dialogTitle = "Audio Settings";
    o.dialogBackgroundColour = juce::Colour (0xff15171b);
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.componentToCentreAround = this;
    o.launchAsync();
}

void MainComponent::showHelp()
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "RE-100R - shortcuts",
        "Space\tplay / pause\n"
        "Enter\tstop and return\n"
        "L\tloop on/off (drag in the top ruler to set a loop region)\n"
        "B\tbypass (hear the original)\n"
        "C\tmetronome click on/off\n"
        "Q\tAuto-Warp (quantise hits to the grid)\n"
        + juce::String (plugin != nullptr
            ? "Ctrl+E\trender the WAV for Drag WAV (then drag it into the DAW)\n"
            : "Ctrl+O / Ctrl+E\topen / export\n"
              "Ctrl+S / Ctrl+Shift+S\tsave project / save as\n"
              "Ctrl+B\tbatch processing\n") +
        "Ctrl+Z / Ctrl+Y\tundo / redo marker edits\n"
        "Mouse wheel\tzoom,  Shift+wheel: scroll,  drag empty area: scroll\n"
        "0 / + / -\tzoom to fit / in / out\n\n"
        "Warp markers\n"
        "Double-click\tadd a marker (snaps to the nearest transient)\n"
        "Drag marker\tmove it on the timeline - stretches both neighbours\n"
        "Shift+drag\tslide the audio under a marker\n"
        "Alt\tdisable snapping while dragging\n"
        "Double-click marker / Delete\tremove\n"
        "Right-click\tmore options (markers at all transients, trim, loop segment ...)\n\n"
        "Trim and fades\n"
        "Yellow flags (bottom)\tdrag to trim start / end\n"
        "Small squares (top)\tdrag to set fade in / fade out\n"
        "Double-click a handle\treset it\n\n"
        "KEY box\tclick to transpose to another key (e.g. A min -> C min)\n\n"
        "Engines: Pro = Rubber Band R3 (best), Transient = R3 short window,\n"
        "Classic = Rubber Band R2, Fast = Signalsmith Stretch.");
}

//============================================================================== plugin
juce::String MainComponent::getStateJson() const
{
    if (loading && stateBeingLoaded.has_value())
        return stateBeingLoaded->toJson ({});
    if (! engine.hasSource())
        return restoredJson;     // e.g. the audio file is missing: keep the DAW's session as it was
    return captureProjectState().toJson ({});
}

void MainComponent::restoreStateJson (const juce::String& json)
{
    if (json.trim().isEmpty())
        return;
    ProjectState st;
    const auto err = st.fromJson (json, {});
    if (err.isNotEmpty())
    {
        status = err;
        repaint();
        return;
    }
    lastStateJson = json;
    if (! engine.hasSource()) restoredJson = json;
    startBar = st.startBar;
    startOnPlay = st.startOnPlay;
    setHostSync (st.hostSync);
    projectFile = juce::File();
    openProjectState (st, {});
}

void MainComponent::setHostSync (bool on)
{
    hostSync = on;
    engine.setHostSyncEnabled (on);
    engine.setHostStartBar (startBar);
    engine.setHostStartOnPlay (startOnPlay);
    updateSyncControls();
}

void MainComponent::updateSyncControls()
{
    if (plugin == nullptr)
        return;
    syncToggle.setToggleState (hostSync, juce::dontSendNotification);
    startBarButton.setButtonText (startOnPlay ? juce::String ("Start: on DAW play") : "Start: DAW bar " + juce::String (startBar));
    startBarButton.setEnabled (hostSync);
    // with DAW sync the tempo comes from the DAW
    tempoKnob.setEnabled (! hostSync);
    targetBpmBox.setEnabled (! hostSync);
    repaint (stripArea);
}

void MainComponent::askStartBar()
{
    auto* w = new juce::AlertWindow ("Start bar", "DAW bar where bar 1 (the downbeat) of the audio starts:", juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("bar", juce::String (startBar));
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), w] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const int bar = w->getTextEditorContents ("bar").getIntValue();
        if (bar >= 1 && bar <= 9999)
        {
            safe->startBar = bar;
            safe->startOnPlay = false;
            safe->setHostSync (safe->hostSync);
            safe->setDirty (true);
        }
    }), true);
}

void MainComponent::showStartMenu()
{
    juce::PopupMenu m;
    m.addItem (1, "On DAW play - from the plugin's playhead, on the DAW's bar line", true, startOnPlay);
    m.addItem (2, "At a fixed DAW bar (" + juce::String (startBar) + ")...", true, ! startOnPlay);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&startBarButton),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         if (r == 1) { safe->startOnPlay = true; safe->setHostSync (safe->hostSync); safe->setDirty (true); }
                         if (r == 2) safe->askStartBar();
                     });
}

void MainComponent::showPluginMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("RE-100R VST3");
    m.addItem (1, "DAW sync (tempo + transport)", true, hostSync);
    m.addItem (4, "Start whenever the DAW starts (from the plugin's playhead)", hostSync, startOnPlay);
    m.addItem (2, "Start at a fixed DAW bar (" + juce::String (startBar) + ")...", hostSync, ! startOnPlay);
    m.addSeparator();
    m.addItem (5, "Load an audio file...");
    m.addItem (3, "How DAW sync works...");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
                     {
                         if (safe == nullptr) return;
                         if (r == 1) { safe->setHostSync (! safe->hostSync); safe->setDirty (true); }
                         if (r == 2) safe->askStartBar();
                         if (r == 5) safe->openFileDialog();
                         if (r == 4) { safe->startOnPlay = true; safe->setHostSync (safe->hostSync); safe->setDirty (true); }
                         if (r == 3)
                             juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "DAW sync",
                                 "With DAW SYNC on, RE-100R plays with the DAW: press play in the DAW and the audio plays "
                                 "in time, at the DAW tempo (tempo changes and automation included), from the DAW position. "
                                 "Jumps and DAW loops are followed sample-accurately.\n\n"
                                 "Start: on DAW play (default) - whenever the DAW starts, the audio starts from the plugin's "
                                 "playhead (click in the waveform to choose), on the DAW's bar line (the next one if the DAW "
                                 "starts in the middle of a bar). When the DAW stops, the playhead goes back there.\n"
                                 "Start: DAW bar N - bar 1 of the audio (the downbeat of the beat grid, see Grid) always sits "
                                 "at DAW bar N, like a clip in the arrangement.\n\n"
                                 "Turn Loop on to repeat the whole audio (or the loop region) while the DAW plays. "
                                 "Warp markers, trim, fades, reverse, pitch and formant work as in the application.\n\n"
                                 "While the DAW is stopped, Play in the plugin previews the audio on its own.\n\n"
                                 "The session (audio file path, markers, settings) is saved in the DAW project; keep the audio "
                                 "file where it is, or RE-100R asks you to locate it.\n\n"
                                 "Pitch, formant and output gain can be automated in the DAW.");
                     });
}

void MainComponent::pluginTimer()
{
    // tempo follows the DAW
    if (hostSync && sourceBpm > 0.0 && engine.getHostTempo() > 0.0)
    {
        const double target = juce::jlimit (25.0, 400.0, 100.0 * engine.getHostTempo() / sourceBpm);
        if (std::abs (tempoKnob.getValue() - target) > 1.0e-4)
        {
            const juce::ScopedValueSetter<bool> svs (applyingState, true);
            tempoKnob.setValue (target);
        }
    }

    // automatable parameters <-> knobs
    Knob* knobs[3] = { &pitchKnob, &formantKnob, &gainKnob };
    juce::RangedAudioParameter* params[3] = { plugin->pitch, plugin->formant, plugin->gain };
    for (int i = 0; i < 3; ++i)
    {
        auto* p = params[i];
        if (p == nullptr) continue;
        const double pv = p->convertFrom0to1 (p->getValue());
        const double kv = knobs[i]->getValue();
        if (std::abs (pv - lastParam[i]) > 1.0e-6 && lastParam[i] < 1.0e8)
        {
            // the DAW moved the parameter (automation, generic editor)
            lastParam[i] = pv;
            if (std::abs (pv - kv) > 1.0e-6)
                knobs[i]->setValue (pv);
        }
        else if (std::abs (pv - kv) > 1.0e-6)
        {
            // the knob moved (or a session was restored): tell the DAW
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 ((float) kv));
            p->endChangeGesture();
            lastParam[i] = p->convertFrom0to1 (p->getValue());
        }
        else
            lastParam[i] = pv;
    }

    if (timerTicks % 3 == 0)
        updateDragWav();

    // session changes -> DAW project state (a few times a second is plenty)
    if (++timerTicks % 10 == 0 && ! loading)
    {
        const auto json = getStateJson();
        if (json != lastStateJson)
        {
            lastStateJson = json;
            if (onStateChanged) onStateChanged (json);
        }
    }
}

//============================================================================== plugin: Drag WAV
juce::String MainComponent::wavRenderKey() const
{
    // everything that changes the rendered audio
    const auto rs = currentRenderSettings();
    juce::String k;
    k << currentFile.getFullPathName() << "|" << currentFile.getSize() << "|" << currentFile.getLastModificationTime().toMilliseconds()
      << "|" << engine.getSourceSampleRate() << "|" << (int) rs.engine << "|" << (reversed ? 1 : 0)
      << "|" << juce::String (rs.params.pitchSemitones, 4) << "|" << juce::String (rs.params.formantSemitones, 4)
      << "|" << (rs.params.preserveFormants ? 1 : 0) << "|" << juce::String (rs.speed, 6)
      << "|" << juce::String (rs.gainDb, 3) << "|" << (rs.normalise ? 1 : 0)
      << "|" << juce::String (rs.edit.trimStart, 6) << "|" << juce::String (rs.edit.trimEnd, 6)
      << "|" << juce::String (rs.edit.fadeIn, 6) << "|" << juce::String (rs.edit.fadeOut, 6);
    for (const auto& m : rs.markers)
        k << "|" << juce::String (m.src, 6) << ":" << juce::String (m.warped, 6);
    return k;
}

juce::File MainComponent::wavFileForKey (const juce::String& key) const
{
    // kept (not temporary): the DAW keeps referring to the file after the drop
    const auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                         .getChildFile ("RE-100R").getChildFile ("Rendered");
    const auto hash = juce::String::toHexString ((juce::int64) key.hashCode64()).paddedLeft ('0', 16).getLastCharacters (8);
    return dir.getChildFile (juce::File::createLegalFileName (exportBaseName()) + "_" + hash + ".wav");
}

void MainComponent::cancelWavRender()
{
    wavJob = nullptr;   // stops the thread
}

void MainComponent::renderWav (WavRender mode)
{
    if (! engine.hasSource() || loading || dragWav.isDragging())
        return;

    const auto key = wavRenderKey();
    if (wavJob != nullptr)
    {
        if (wavJob->key == key)
            return;   // already rendering exactly this
        cancelWavRender();
    }

    auto file = wavFileForKey (key);
    if (file.existsAsFile())
    {
        if (mode == WavRender::newTake)
        {
            // render again on request: a new file, the DAW may still use the previous one
            const auto base = file.getFileNameWithoutExtension();
            for (int n = 2; file.existsAsFile(); ++n)
                file = file.getSiblingFile (base + "_" + juce::String (n) + ".wav");
        }
        else
        {
            renderedKey = key;
            renderedFile = file;
            updateDragWav();
            return;
        }
    }

    failedKey.clear();
    wavJob = std::make_unique<WavRenderJob> (engine.getSource(), engine.getSourceSampleRate(), currentRenderSettings(), file, key);
    wavJob->startThread (juce::Thread::Priority::low);
    dragWav.setState (DragWavButton::State::rendering, 0.0);
}

void MainComponent::updateDragWav()
{
    if (plugin == nullptr || dragWav.isDragging())
        return;

    dragWav.setHasPrevious (renderedFile != juce::File());
    reRenderButton.setEnabled (engine.hasSource() && ! loading);
    // the re-render button is lit while there are changes that are not rendered yet
    bool changesPending = false;
    const juce::ErasedScopeGuard lit { [&] { reRenderButton.setToggleState (changesPending, juce::dontSendNotification); } };

    if (! engine.hasSource() || loading)
    {
        cancelWavRender();
        dragWav.setState (DragWavButton::State::noAudio);
        return;
    }

    const auto key = wavRenderKey();
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;

    if (wavJob != nullptr)
    {
        if (wavJob->finished)
        {
            if (wavJob->ok)
            {
                renderedKey = wavJob->key;
                renderedFile = wavJob->file;
                status = "Rendered " + renderedFile.getFileName() + " - drag \"Drag WAV\" into the DAW";
                repaint();
            }
            else
            {
                failedKey = wavJob->key;
                if (wavJob->error.isNotEmpty())
                {
                    status = "Drag WAV: " + wavJob->error;
                    repaint();
                }
            }
            wavJob = nullptr;
        }
        else if (wavJob->key != key)
        {
            cancelWavRender();   // the settings changed while rendering: start again once they settle
            pendingKey = key;
            pendingSince = now;
        }
        else
        {
            dragWav.setState (DragWavButton::State::rendering, wavJob->progress.load());
            return;
        }
    }

    if (key == renderedKey && renderedFile.existsAsFile())
    {
        dragWav.setFile (renderedFile);
        dragWav.setState (DragWavButton::State::ready);
        return;
    }

    if (key != pendingKey)
    {
        pendingKey = key;
        pendingSince = now;

        // rendered before (same audio and settings)? use that file
        const auto cached = wavFileForKey (key);
        if (cached.existsAsFile())
        {
            renderedKey = key;
            renderedFile = cached;
            dragWav.setFile (cached);
            dragWav.setState (DragWavButton::State::ready);
            return;
        }
    }

    if (key == failedKey)
    {
        dragWav.setState (DragWavButton::State::failed);
        return;
    }

    dragWav.setState (DragWavButton::State::stale);
    changesPending = true;

    // render on its own once the edits have settled for a moment
    if (autoRenderWav && now - pendingSince > 1.2)
        renderWav (WavRender::automatic);
}

void MainComponent::showDragWavMenu()
{
    const bool ready = dragWav.getState() == DragWavButton::State::ready;
    juce::PopupMenu m;
    m.addSectionHeader ("Drag WAV - drag the processed audio into the DAW");
    m.addItem (1, ready ? "Render again as a new WAV (Ctrl+E)" : "Render now (Ctrl+E)", engine.hasSource() && ! loading);
    m.addItem (2, "Render automatically after changes", true, autoRenderWav);
    m.addItem (3, "Normalise to -0.3 dBFS", true, normaliseExport);
    m.addSeparator();
    m.addItem (4, "Show the WAV file", ready);
    m.addItem (5, "Open the folder of rendered WAVs");
    m.addSeparator();
    m.addItem (6, "How Drag WAV works...");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&dragWav),
                     [safe = juce::Component::SafePointer<MainComponent> (this), ready] (int r)
                     {
                         if (safe == nullptr) return;
                         if (r == 1) safe->renderWav (ready ? WavRender::newTake : WavRender::now);
                         if (r == 2)
                         {
                             safe->autoRenderWav = ! safe->autoRenderWav;
                             safe->settings->setValue ("autoRenderWav", safe->autoRenderWav);
                         }
                         if (r == 3) { safe->normaliseExport = ! safe->normaliseExport; safe->updateDragWav(); }
                         if (r == 4) safe->renderedFile.revealToUser();
                         if (r == 5)
                         {
                             auto dir = safe->wavFileForKey ({}).getParentDirectory();
                             dir.createDirectory();
                             dir.startAsProcess();
                         }
                         if (r == 6)
                             juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Drag WAV",
                                 "Drag WAV renders the audio exactly as you hear it - time-stretched and warped, at the "
                                 "current tempo (the DAW tempo with DAW SYNC on), with pitch, formant, trim, fades, reverse "
                                 "and output gain - into a 24-bit WAV file.\n\n"
                                 "When the button turns blue and says \"Drag WAV\", drag it into the DAW: drop it on an empty "
                                 "area of the arrangement to get a new audio track, or on an existing audio track.\n\n"
                                 "The file is rendered automatically a moment after you stop editing (or click the button / "
                                 "press Ctrl+E). After every change it is rendered again (the button says \"Re-render\" and the "
                                 "round-arrow button next to it lights up until the new WAV is ready); the round-arrow button "
                                 "or Ctrl+E renders a new WAV at any time. Earlier WAVs are kept, so clips already in the DAW "
                                 "do not change. Files are kept in Documents\\RE-100R\\Rendered, because the DAW keeps "
                                 "using them; use \"Collect all and save\" in the DAW to copy them into the project, and "
                                 "clean the folder from time to time.");
                     });
}

} // namespace re100r
