#include "MainComponent.h"
#include "dsp/OfflineRenderer.h"

namespace re100r
{

namespace
{
    constexpr int headerH = 76;
    constexpr int footerH = 24;
    constexpr int meterW = 104;

    juce::String signedValue (double v, int decimals, const juce::String& unit)
    {
        return (v > 0.00001 ? "+" : "") + juce::String (v, decimals) + unit;
    }

    double parseNumber (const juce::String& s)
    {
        return s.retainCharacters ("-+0123456789.,").replaceCharacter (',', '.').getDoubleValue();
    }

    //==========================================================================
    class ExportJob final : public juce::ThreadWithProgressWindow
    {
    public:
        ExportJob (const juce::AudioBuffer<float>& src, double sr, RenderSettings rs, juce::File f, int fmt)
            : ThreadWithProgressWindow ("Exporting " + f.getFileName(), true, true),
              source (src), sampleRate (sr), settings (std::move (rs)), file (std::move (f)), formatId (fmt) {}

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
            std::unique_ptr<juce::AudioFormat> format;
            int bits = 24;
            auto sampleFormat = juce::AudioFormatWriterOptions::SampleFormat::integral;
            switch (formatId)
            {
                case 2: format = std::make_unique<juce::WavAudioFormat>(); bits = 32; sampleFormat = juce::AudioFormatWriterOptions::SampleFormat::floatingPoint; break;
                case 3: format = std::make_unique<juce::WavAudioFormat>(); bits = 16; break;
                case 4: format = std::make_unique<juce::AiffAudioFormat>(); break;
                case 5: format = std::make_unique<juce::FlacAudioFormat>(); break;
                default: format = std::make_unique<juce::WavAudioFormat>(); break;
            }

            juce::TemporaryFile temp (file);
            {
                std::unique_ptr<juce::OutputStream> os (temp.getFile().createOutputStream().release());
                if (os == nullptr) { error = "Cannot write to " + file.getFullPathName(); return; }

                const auto opts = juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                      .withNumChannels (out.getNumChannels()).withBitsPerSample (bits)
                                      .withSampleFormat (sampleFormat);
                auto writer = format->createWriterFor (os, opts);
                if (writer == nullptr) { error = "This format does not support these settings."; return; }
                if (! writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples()))
                {
                    error = "Writing failed (disk full?).";
                    return;
                }
            }
            if (! temp.overwriteTargetFileWithTemporary())
                error = "Cannot replace " + file.getFullPathName();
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
        int formatId;
        juce::String error;
    };
}

//==============================================================================
MainComponent::MainComponent()
    : tempoKnob ("TEMPO", 25.0, 400.0, 100.0, 0.1, [] (double v) { return juce::String (v, 1) + " %"; }),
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

    // ---- audio device
    {
        auto xml = settings->getXmlValue ("audioDevice");
        const auto err = engine.getDeviceManager().initialise (0, 2, xml.get(), true);
        if (err.isNotEmpty())
            status = "Audio device: " + err;
    }

    // ---- header
    for (auto* b : { &undoButton, &redoButton, &playButton, &stopButton, &loopButton })
        addAndMakeVisible (b);
    for (auto* b : { &openButton, &exportButton, &bypassButton, &metersButton, &settingsButton, &helpButton })
        addAndMakeVisible (b);

    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    openButton.onClick = [this] { openFileDialog(); };
    openButton.setTooltip ("Open an audio file (Ctrl+O)");
    exportButton.onClick = [this] { exportDialog(); };
    exportButton.setTooltip ("Render the stretched / warped audio to a file (Ctrl+E)");
    playButton.onClick = [this] { togglePlay(); };
    stopButton.onClick = [this] { engine.stop(); };
    loopButton.onClick = [this] { loopOn = loopButton.getToggleState(); updateLoop(); };

    bypassButton.setClickingTogglesState (true);
    bypassButton.setTooltip ("Play the original audio without stretching (B)");
    bypassButton.onClick = [this] { engine.setBypass (bypassButton.getToggleState()); };

    tempoKnob.setSkewForCentre (100.0);
    tempoKnob.slider().setTooltip ("Global tempo (double-click resets to 100 %)");
    tempoKnob.onChange = [this] (double) { setSpeedFromTempoKnob(); };
    pitchKnob.slider().setTooltip ("Pitch shift in semitones (independent of tempo)");
    pitchKnob.onChange = [this] (double) { updateStretchParams(); };
    formantKnob.slider().setTooltip ("Formant shift in semitones");
    formantKnob.onChange = [this] (double) { updateStretchParams(); };
    gainKnob.onChange = [this] (double v) { engine.setOutputGainDb ((float) v); };
    gainKnob.slider().setTooltip ("Output gain");
    keepFormants.setTooltip ("Preserve formants when pitch shifting (natural voices)");
    keepFormants.onClick = [this] { updateStretchParams(); };
    for (auto* c : std::initializer_list<juce::Component*> { &tempoKnob, &pitchKnob, &formantKnob, &gainKnob, &keepFormants, &srcBpmBox, &targetBpmBox })
        addAndMakeVisible (c);

    srcBpmBox.onEdit = [this] (const juce::String& t)
    {
        const double b = parseNumber (t);
        if (b >= 20.0 && b <= 400.0) setSourceBpm (b);
        updateBpmBoxes();
    };
    targetBpmBox.onEdit = [this] (const juce::String& t)
    {
        const double b = parseNumber (t);
        if (b >= 5.0 && sourceBpm > 0.0)
            tempoKnob.setValue (juce::jlimit (25.0, 400.0, 100.0 * b / sourceBpm));
        updateBpmBoxes();
    };

    for (int i = 0; i < (int) EngineType::numEngines; ++i)
        engineBox.addItem (juce::String::fromUTF8 (engineName ((EngineType) i)), i + 1);
    engineBox.setTooltip ("Stretch algorithm: Pro = Rubber Band R3 (best quality), Transient = R3 short window "
                          "(drums), Classic = R2 (low CPU), Fast = Signalsmith Stretch");
    engineBox.onChange = [this]
    {
        engine.setEngineType ((EngineType) (engineBox.getSelectedId() - 1));
        settings->setValue ("engine", engineBox.getSelectedId());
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

    // ---- body
    warpView.onMarkersEdited = [this] (bool commit) { markersEdited (commit); };
    warpView.onSeek = [this] (double s) { engine.seekToSource (s); };
    warpView.onLoopChanged = [this] (double s0, double s1)
    {
        loopStartSrc = s0;
        loopEndSrc = s1;
        if (! loopOn && s1 > s0 + 0.01) { loopOn = true; loopButton.setToggleState (true, juce::dontSendNotification); }
        updateLoop();
    };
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
    updateUndoButtons();
    setWantsKeyboardFocus (true);
    setSize (1560, 860);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    loadGeneration.fetch_add (1);
    pool.removeAllJobs (true, 4000);
    saveSettings();
}

void MainComponent::saveSettings()
{
    if (auto xml = engine.getDeviceManager().createStateXml())
        settings->setValue ("audioDevice", xml.get());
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
        g.setColour (Colours::accent);
        g.drawText ("WARP", text.withTrimmedLeft (bw + 6.0f), juce::Justification::centredLeft);
    }();

    for (int x : separators)
        drawVerticalSeparator (g, x, 12, headerH - 12);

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
        left << currentFile.getFileName() << "    " << juce::String (engine.getSourceSampleRate() / 1000.0, 1) << " kHz  "
             << (engine.getSource().getNumChannels() > 1 ? "stereo" : "mono") << "    " << formatTime (inLen) << "  "
             << juce::String::fromUTF8 ("\xe2\x86\x92") << "  " << formatTime (outLen) << "    "
             << engineShortName (engine.getEngineType()) << " engine";
        if (bpmDetected) left << "    detected " << juce::String (analysis.bpm, 2) << " BPM";
    }
    else
        left = "No file loaded";
    if (status.isNotEmpty()) left << "    |    " << status;

    g.setColour (Colours::textDim);
    g.drawText (left, f.reduced (10, 0), juce::Justification::centredLeft);

    juce::String right;
    right << "CPU " << juce::String ((int) std::round (engine.getCpuLoad() * 100.0f)) << " %    "
          << juce::String (engine.getDeviceSampleRate() / 1000.0, 1) << " kHz output";
    g.setColour (Colours::textFaint);
    g.drawText (right, f.reduced (10, 0), juce::Justification::centredRight);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (headerH).reduced (12, 0);
    footerArea = r.removeFromBottom (footerH);

    // the full header needs ~1470 px; on narrower windows the wordmark collapses to the icon
    compactLogo = header.getWidth() < 1500;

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
    openButton.setBounds (centreY (take (60), btnH));
    gap (6);
    exportButton.setBounds (centreY (take (68), btnH));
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
    sep();

    // right-hand group
    helpButton.setBounds (centreY (header.removeFromRight (30), btnH));
    header.removeFromRight (6);
    settingsButton.setBounds (centreY (header.removeFromRight (80), btnH));
    header.removeFromRight (6);
    metersButton.setBounds (centreY (header.removeFromRight (72), btnH));
    header.removeFromRight (12);
    engineBox.setBounds (centreY (header.withWidth (juce::jlimit (130, 200, header.getWidth())), btnH));

    // body
    if (metersButton.getToggleState())
    {
        meter.setVisible (true);
        meter.setBounds (r.removeFromRight (meterW));
    }
    else
        meter.setVisible (false);

    const int specH = juce::jlimit (150, 300, (int) (r.getHeight() * 0.32));
    spectrum.setBounds (r.removeFromBottom (specH));
    warpView.setBounds (r);
}

//==============================================================================
void MainComponent::timerCallback()
{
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
    const int code = k.getKeyCode();

    if (code == juce::KeyPress::spaceKey)              { togglePlay(); return true; }
    if (code == juce::KeyPress::returnKey)             { engine.stop(); return true; }
    if (code == juce::KeyPress::homeKey)               { engine.seekToSource (0.0); return true; }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) { warpView.deleteSelectedMarker(); return true; }

    if (mods.isCommandDown())
    {
        if (code == 'Z' && mods.isShiftDown()) { redo(); return true; }
        if (code == 'Z') { undo(); return true; }
        if (code == 'Y') { redo(); return true; }
        if (code == 'O') { openFileDialog(); return true; }
        if (code == 'E') { exportDialog(); return true; }
        return false;
    }

    const auto c = juce::CharacterFunctions::toUpperCase (k.getTextCharacter());
    if (c == 'L') { loopButton.triggerClick(); return true; }
    if (c == 'B') { bypassButton.triggerClick(); return true; }
    if (c == '0') { warpView.zoomToFit(); return true; }
    if (c == '+' || c == '=') { warpView.zoomBy (0.66, warpMap.warpedAt (engine.getSourcePosition()) / speed); return true; }
    if (c == '-') { warpView.zoomBy (1.5, warpMap.warpedAt (engine.getSourcePosition()) / speed); return true; }
    return false;
}

//==============================================================================
bool MainComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (engine.getFormatManager().findFormatForFileExtension (juce::File (f).getFileExtension()) != nullptr)
            return true;
    return false;
}

void MainComponent::filesDropped (const juce::StringArray& files, int, int)
{
    for (auto& f : files)
        if (engine.getFormatManager().findFormatForFileExtension (juce::File (f).getFileExtension()) != nullptr)
        {
            loadFile (juce::File (f));
            return;
        }
}

void MainComponent::openFileDialog()
{
    const auto dir = juce::File (settings->getValue ("lastDir", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getFullPathName()));
    auto chooser = std::make_shared<juce::FileChooser> ("Open audio file", dir, engine.getFormatManager().getWildcardForAllFormats());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile()) loadFile (f);
                          });
}

void MainComponent::loadFile (const juce::File& file)
{
    const int gen = loadGeneration.fetch_add (1) + 1;
    loading = true;
    currentFile = file;
    status.clear();
    settings->setValue ("lastDir", file.getParentDirectory().getFullPathName());
    repaint();

    juce::Component::SafePointer<MainComponent> safe (this);
    auto* fm = &engine.getFormatManager();

    pool.addJob ([safe, fm, file, gen, this]
    {
        auto buffer = std::make_shared<juce::AudioBuffer<float>>();
        double sr = 0.0;
        juce::String error;
        const bool ok = AudioEngine::decodeFile (*fm, file, *buffer, sr, error);
        auto result = std::make_shared<AnalysisResult>();
        if (ok && loadGeneration.load() == gen)
            *result = analyseAudio (*buffer, sr);

        juce::MessageManager::callAsync ([safe, buffer, result, sr, ok, error, gen]
        {
            if (safe == nullptr || safe->loadGeneration.load() != gen) return;
            auto& self = *safe;
            self.loading = false;
            if (! ok)
            {
                self.status = error;
                self.repaint();
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Cannot open file", error);
                return;
            }

            self.engine.setSource (std::move (*buffer), sr);
            self.peaks.build (self.engine.getSource());
            self.analysis = *result;

            self.warpMap.clear();
            self.warpMap.setSourceLength (self.engine.getSourceLengthSeconds());
            self.undoStack.clear();
            self.redoStack.clear();
            self.lastCommitted.clear();
            self.loopStartSrc = self.loopEndSrc = 0.0;
            self.updateLoop();
            self.engine.setWarpMap (self.warpMap);

            self.bpmDetected = self.analysis.bpm > 0.0;
            self.warpView.setAnalysis (&self.analysis);
            self.warpView.setSource (sr, self.engine.getSource().getNumSamples());
            self.setSourceBpm (self.bpmDetected ? self.analysis.bpm : 120.0);
            self.warpView.zoomToFit();
            self.updateUndoButtons();
            self.repaint();
        });
    });
}

//==============================================================================
void MainComponent::markersEdited (bool commit)
{
    engine.setWarpMap (warpMap);
    if (commit)
    {
        pushUndo();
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
}

void MainComponent::updateUndoButtons()
{
    undoButton.setEnabled (! undoStack.empty());
    redoButton.setEnabled (! redoStack.empty());
}

//==============================================================================
void MainComponent::setSourceBpm (double bpm)
{
    sourceBpm = bpm;
    warpView.setGrid (bpm, bpmDetected ? analysis.firstBeat : 0.0);
    updateBpmBoxes();
}

void MainComponent::setSpeedFromTempoKnob()
{
    speed = tempoKnob.getValue() / 100.0;
    engine.setSpeed (speed);
    warpView.setSpeed (speed);
    updateBpmBoxes();
    repaint (footerArea);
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

//==============================================================================
void MainComponent::exportDialog()
{
    if (! engine.hasSource())
        return;

    juce::PopupMenu m;
    m.addSectionHeader ("Export format");
    m.addItem (1, "WAV  24-bit");
    m.addItem (2, "WAV  32-bit float");
    m.addItem (3, "WAV  16-bit");
    m.addItem (4, "AIFF 24-bit");
    m.addItem (5, "FLAC 24-bit");
    m.addSeparator();
    m.addItem (10, "Normalise to -0.3 dBFS", true, normaliseExport);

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

                         const juce::String ext = r == 4 ? ".aif" : (r == 5 ? ".flac" : ".wav");
                         const auto suggested = safe->currentFile.getSiblingFile (safe->currentFile.getFileNameWithoutExtension()
                                                    + "_" + juce::String (safe->sourceBpm * safe->speed, 1) + "bpm" + ext);
                         auto chooser = std::make_shared<juce::FileChooser> ("Export audio", suggested, "*" + ext);
                         chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                               [safe, chooser, r, ext] (const juce::FileChooser& fc)
                                               {
                                                   auto f = fc.getResult();
                                                   if (safe == nullptr || f == juce::File()) return;
                                                   if (! f.hasFileExtension (ext)) f = f.withFileExtension (ext);
                                                   safe->startExport (f, r);
                                               });
                     });
}

void MainComponent::startExport (const juce::File& file, int formatId)
{
    engine.pause();

    RenderSettings rs;
    rs.engine = engine.getEngineType();
    rs.params.pitchSemitones = (float) pitchKnob.getValue();
    rs.params.formantSemitones = (float) formantKnob.getValue();
    rs.params.preserveFormants = keepFormants.getToggleState();
    rs.speed = speed;
    rs.markers = warpMap.getMarkers();
    rs.gainDb = gainKnob.getValue();
    rs.normalise = normaliseExport;

    auto* job = new ExportJob (engine.getSource(), engine.getSourceSampleRate(), std::move (rs), file, formatId);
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
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "RE-100R Warp - shortcuts",
        "Space\tplay / pause\n"
        "Enter\tstop and return\n"
        "L\tloop on/off (drag in the top ruler to set a loop region)\n"
        "B\tbypass (hear the original)\n"
        "Ctrl+O / Ctrl+E\topen / export\n"
        "Ctrl+Z / Ctrl+Y\tundo / redo marker edits\n"
        "Mouse wheel\tzoom,  Shift+wheel: scroll,  drag empty area: scroll\n"
        "0 / + / -\tzoom to fit / in / out\n\n"
        "Warp markers\n"
        "Double-click\tadd a marker (snaps to the nearest transient)\n"
        "Drag marker\tmove it on the timeline - stretches both neighbours\n"
        "Shift+drag\tslide the audio under a marker\n"
        "Alt\tdisable snapping while dragging\n"
        "Double-click marker / Delete\tremove\n"
        "Right-click\tmore options (markers at all transients, loop segment ...)\n\n"
        "Engines: Pro = Rubber Band R3 (best), Transient = R3 short window,\n"
        "Classic = Rubber Band R2, Fast = Signalsmith Stretch.");
}

} // namespace re100r
