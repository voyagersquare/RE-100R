#include "BatchWindow.h"

namespace re100r
{

namespace
{
    constexpr int keyItemBase = 100;   // combo id = keyItemBase + tonic + (minor ? 12 : 0); 1 = keep

    void styleEditor (juce::Label& l)
    {
        l.setJustificationType (juce::Justification::centred);
        l.setFont (Fonts::bold (13.5f));
        l.setColour (juce::Label::textColourId, Colours::text);
        l.setColour (juce::Label::backgroundColourId, Colours::valueBox);
        l.setEditable (true, true, false);
    }
}

//==============================================================================
BatchComponent::BatchComponent (juce::AudioFormatManager& fm, juce::PropertiesFile& s)
    : juce::Thread ("RE-100R batch"), formats (fm), settings (s)
{
    list.setRowHeight (24);
    list.setMultipleSelectionEnabled (true);
    list.setColour (juce::ListBox::backgroundColourId, Colours::panelBg);
    list.setColour (juce::ListBox::outlineColourId, Colours::divider);
    list.setOutlineThickness (1);
    addAndMakeVisible (list);

    for (auto* b : { &addFilesButton, &addFolderButton, &removeButton, &clearButton, &outputButton, &outputResetButton, &startButton })
        addAndMakeVisible (b);
    addFilesButton.onClick = [this] { chooseFiles(); };
    addFolderButton.onClick = [this] { chooseFolder(); };
    removeButton.onClick = [this] { removeSelected(); };
    clearButton.onClick = [this]
    {
        const juce::ScopedLock sl (itemLock);
        items.clear();
        list.updateContent();
        updateControls();
    };
    outputButton.onClick = [this] { chooseOutput(); };
    outputResetButton.onClick = [this] { outputFolder = juce::File(); updateControls(); };
    startButton.onClick = [this]
    {
        if (isThreadRunning()) signalThreadShouldExit();
        else start();
    };

    // tempo
    addAndMakeVisible (tempoToggle);
    addAndMakeVisible (smartToggle);
    tempoToggle.setToggleState (settings.getBoolValue ("batchMatchTempo", true), juce::dontSendNotification);
    smartToggle.setToggleState (settings.getBoolValue ("batchSmart", true), juce::dontSendNotification);
    tempoToggle.onClick = [this] { updateControls(); };
    smartToggle.setTooltip ("A 64 BPM file is treated as 128 BPM (and vice versa) when that is the smaller change");
    styleEditor (bpmEditor);
    bpmEditor.setText (juce::String (settings.getDoubleValue ("batchBpm", 120.0), 2), juce::dontSendNotification);
    bpmEditor.onTextChange = [this]
    {
        const double b = bpmEditor.getText().retainCharacters ("0123456789.,").replaceCharacter (',', '.').getDoubleValue();
        bpmEditor.setText (juce::String (juce::jlimit (20.0, 400.0, b > 0 ? b : 120.0), 2), juce::dontSendNotification);
    };
    addAndMakeVisible (bpmEditor);

    // key
    keyBox.addItem ("Keep original key", 1);
    keyBox.addSeparator();
    for (int minor = 0; minor < 2; ++minor)
        for (int t = 0; t < 12; ++t)
            keyBox.addItem (keyName ({ t, minor == 1, 1.0f }), keyItemBase + t + minor * 12);
    keyBox.setSelectedId (settings.getIntValue ("batchKey", 1), juce::dontSendNotification);
    keyBox.setTooltip ("Every file is analysed and shifted by the smallest interval to this key "
                       "(major <-> minor uses the relative key)");
    addAndMakeVisible (keyBox);

    pitchSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    pitchSlider.setRange (-12.0, 12.0, 1.0);
    pitchSlider.setValue (0.0, juce::dontSendNotification);
    pitchSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    pitchSlider.setTextValueSuffix (" st");
    pitchSlider.setDoubleClickReturnValue (true, 0.0);
    pitchSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    pitchSlider.setColour (juce::Slider::textBoxBackgroundColourId, Colours::valueBox);
    addAndMakeVisible (pitchSlider);

    for (int i = 0; i < (int) EngineType::numEngines; ++i)
        engineBox.addItem (juce::String::fromUTF8 (engineName ((EngineType) i)), i + 1);
    engineBox.setSelectedId (1, juce::dontSendNotification);
    addAndMakeVisible (engineBox);
    addAndMakeVisible (formantToggle);

    for (int f = 1; f <= 5; ++f)
        formatBox.addItem (exportFormatName ((ExportFormat) f), f);
    formatBox.setSelectedId (juce::jlimit (1, 5, settings.getIntValue ("batchFormat", 1)), juce::dontSendNotification);
    addAndMakeVisible (formatBox);
    normaliseToggle.setToggleState (settings.getBoolValue ("batchNormalise", false), juce::dontSendNotification);
    addAndMakeVisible (normaliseToggle);

    outputFolder = juce::File (settings.getValue ("batchOut"));
    if (! outputFolder.isDirectory()) outputFolder = juce::File();
    outputButton.setTooltip ("Folder for the processed files");

    addAndMakeVisible (progress);
    progress.setColour (juce::ProgressBar::foregroundColourId, Colours::accent);
    progress.setColour (juce::ProgressBar::backgroundColourId, Colours::valueBox);

    captions = { { &tempoToggle, "TEMPO" }, { &keyBox, "KEY" }, { &pitchSlider, "EXTRA PITCH" },
                 { &engineBox, "ENGINE" }, { &formatBox, "FORMAT" }, { &outputButton, "OUTPUT FOLDER" } };

    updateControls();
    setSize (820, 560);
}

BatchComponent::~BatchComponent()
{
    stopThread (10000);
    saveDefaults();
}

void BatchComponent::saveDefaults()
{
    settings.setValue ("batchMatchTempo", tempoToggle.getToggleState());
    settings.setValue ("batchSmart", smartToggle.getToggleState());
    settings.setValue ("batchBpm", bpmEditor.getText().getDoubleValue());
    settings.setValue ("batchKey", keyBox.getSelectedId());
    settings.setValue ("batchFormat", formatBox.getSelectedId());
    settings.setValue ("batchNormalise", normaliseToggle.getToggleState());
    settings.setValue ("batchOut", outputFolder.getFullPathName());
}

void BatchComponent::setDefaults (double bpm, EngineType engine)
{
    if (isThreadRunning()) return;
    if (bpm > 0.0) bpmEditor.setText (juce::String (bpm, 2), juce::dontSendNotification);
    engineBox.setSelectedId ((int) engine + 1, juce::dontSendNotification);
}

//==============================================================================
bool BatchComponent::isAudioFile (const juce::File& f) const
{
    return f.existsAsFile() && formats.findFormatForFileExtension (f.getFileExtension()) != nullptr;
}

void BatchComponent::addFiles (const juce::Array<juce::File>& files)
{
    if (isThreadRunning()) return;
    const juce::ScopedLock sl (itemLock);
    for (auto& f : files)
    {
        if (f.isDirectory())
        {
            juce::Array<juce::File> inside;
            for (const auto& entry : juce::RangedDirectoryIterator (f, true, "*", juce::File::findFiles))
                inside.add (entry.getFile());
            inside.sort();
            for (auto& g : inside)
                if (isAudioFile (g) && std::none_of (items.begin(), items.end(), [&] (const Item& i) { return i.file == g; }))
                    items.push_back (Item { g, {}, false, false });
        }
        else if (isAudioFile (f) && std::none_of (items.begin(), items.end(), [&] (const Item& i) { return i.file == f; }))
            items.push_back (Item { f, {}, false, false });
    }
    list.updateContent();
    list.repaint();
    updateControls();
}

void BatchComponent::filesDropped (const juce::StringArray& files, int, int)
{
    juce::Array<juce::File> fs;
    for (auto& f : files) fs.add (juce::File (f));
    addFiles (fs);
}

void BatchComponent::removeSelected()
{
    if (isThreadRunning()) return;
    const juce::ScopedLock sl (itemLock);
    const auto rows = list.getSelectedRows();
    for (int i = rows.size(); --i >= 0;)
    {
        const int r = rows[i];
        if (r >= 0 && r < (int) items.size()) items.erase (items.begin() + r);
    }
    list.deselectAllRows();
    list.updateContent();
    updateControls();
}

void BatchComponent::chooseFiles()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Add audio files",
                       juce::File (settings.getValue ("lastDir")), formats.getWildcardForAllFormats());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [safe = juce::Component::SafePointer<BatchComponent> (this), chooser] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr) safe->addFiles (fc.getResults());
                          });
}

void BatchComponent::chooseFolder()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Add all audio files in a folder (including sub-folders)",
                                                        juce::File (settings.getValue ("lastDir")));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<BatchComponent> (this), chooser] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr && fc.getResult().isDirectory()) safe->addFiles ({ fc.getResult() });
                          });
}

void BatchComponent::chooseOutput()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Output folder", outputFolder.isDirectory() ? outputFolder
                                                            : juce::File (settings.getValue ("lastDir")));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<BatchComponent> (this), chooser] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || ! fc.getResult().isDirectory()) return;
                              safe->outputFolder = fc.getResult();
                              safe->updateControls();
                          });
}

void BatchComponent::updateControls()
{
    const bool busy = isThreadRunning();
    const bool any = ! items.empty();
    for (auto* c : std::initializer_list<juce::Component*> { &addFilesButton, &addFolderButton, &removeButton, &clearButton,
                                                             &tempoToggle, &smartToggle, &bpmEditor, &keyBox, &pitchSlider,
                                                             &engineBox, &formantToggle, &formatBox, &normaliseToggle,
                                                             &outputButton, &outputResetButton })
        c->setEnabled (! busy);
    bpmEditor.setEnabled (! busy && tempoToggle.getToggleState());
    smartToggle.setEnabled (! busy && tempoToggle.getToggleState());
    outputResetButton.setVisible (outputFolder != juce::File());
    outputButton.setButtonText (outputFolder == juce::File() ? juce::String ("Next to source files") : outputFolder.getFullPathName());
    startButton.setButtonText (busy ? "Cancel" : "Start");
    startButton.setEnabled (busy || any);
    startButton.setToggleState (! busy && any, juce::dontSendNotification);
    resized();
    repaint();
}

BatchSettings BatchComponent::collectSettings() const
{
    BatchSettings b;
    b.matchTempo = tempoToggle.getToggleState();
    b.targetBpm = bpmEditor.getText().getDoubleValue();
    b.smartTempo = smartToggle.getToggleState();
    const int k = keyBox.getSelectedId();
    if (k >= keyItemBase)
        b.targetKey = MusicalKey { (k - keyItemBase) % 12, (k - keyItemBase) >= 12, 1.0f };
    b.extraPitch = pitchSlider.getValue();
    b.engine = (EngineType) (engineBox.getSelectedId() - 1);
    b.preserveFormants = formantToggle.getToggleState();
    b.format = (ExportFormat) formatBox.getSelectedId();
    b.normalise = normaliseToggle.getToggleState();
    b.outputFolder = outputFolder;
    return b;
}

void BatchComponent::start()
{
    {
        const juce::ScopedLock sl (itemLock);
        if (items.empty()) return;
        for (auto& i : items) { i.status.clear(); i.done = i.failed = false; }
    }
    running = collectSettings();
    if (! running.matchTempo && ! running.targetKey.isValid() && std::abs (running.extraPitch) < 0.01)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Nothing to do",
                                                "Choose a target tempo, a key or a pitch shift first.");
        return;
    }
    saveDefaults();
    summary.clear();
    progressValue = 0.0;
    startThread (juce::Thread::Priority::normal);
    startTimerHz (10);
    updateControls();
}

void BatchComponent::run()
{
    int n;
    {
        const juce::ScopedLock sl (itemLock);
        n = (int) items.size();
    }
    int ok = 0, failed = 0;
    for (int i = 0; i < n && ! threadShouldExit(); ++i)
    {
        juce::File f;
        {
            const juce::ScopedLock sl (itemLock);
            f = items[(size_t) i].file;
            items[(size_t) i].status = "processing...";
        }
        currentItem = i;
        currentProgress = 0.0;
        const auto r = processBatchFile (f, running, formats, [this] (double p)
        {
            currentProgress = p;
            return ! threadShouldExit();
        });

        const juce::ScopedLock sl (itemLock);
        auto& it = items[(size_t) i];
        if (threadShouldExit() && ! r.ok)
        {
            it.status = "cancelled";
            break;
        }
        it.done = true;
        it.failed = ! r.ok;
        if (r.ok)
        {
            ++ok;
            juce::String s;
            if (r.detectedBpm > 0) s << juce::String (r.detectedBpm, 1) << " BPM";
            if (r.detectedKey.isValid()) s << (s.isEmpty() ? "" : ", ") << keyName (r.detectedKey, true);
            s << "  " << juce::String::fromUTF8 ("\xe2\x86\x92") << "  " << r.output.getFileName();
            it.status = s;
        }
        else
        {
            ++failed;
            it.status = r.error;
        }
    }
    currentItem = -1;
    summary = juce::String (ok) + " done" + (failed > 0 ? ", " + juce::String (failed) + " failed" : juce::String())
              + (threadShouldExit() ? " (cancelled)" : "");
}

void BatchComponent::timerCallback()
{
    int n;
    {
        const juce::ScopedLock sl (itemLock);
        n = juce::jmax (1, (int) items.size());
    }
    const int c = currentItem.load();
    if (c >= 0) progressValue = (c + currentProgress.load()) / n;
    list.repaint();
    if (! isThreadRunning())
    {
        stopTimer();
        progressValue = summary.contains ("cancelled") ? progressValue : 1.0;
        updateControls();
        if (outputFolder.isDirectory() && ! summary.startsWith ("0 done")) outputFolder.revealToUser();
    }
    repaint();
}

//==============================================================================
int BatchComponent::getNumRows()
{
    const juce::ScopedLock sl (itemLock);
    return (int) items.size();
}

void BatchComponent::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    Item it;
    {
        const juce::ScopedLock sl (itemLock);
        if (row < 0 || row >= (int) items.size()) return;
        it = items[(size_t) row];
    }
    if (selected)
        g.fillAll (Colours::accentDeep.withAlpha (0.45f));
    else if (row % 2)
        g.fillAll (juce::Colours::white.withAlpha (0.02f));

    const bool active = row == currentItem.load();
    g.setFont (Fonts::regular (13.0f));
    g.setColour (Colours::text);
    g.drawText (it.file.getFileName(), 10, 0, w / 2 - 14, h, juce::Justification::centredLeft, true);

    juce::String status = it.status;
    if (active) status = "processing  " + juce::String ((int) (currentProgress.load() * 100.0)) + " %";
    g.setColour (it.failed ? juce::Colour (0xffe06060) : (it.done ? Colours::accentBright : Colours::textDim));
    g.drawText (status, w / 2, 0, w / 2 - 10, h, juce::Justification::centredLeft, true);
}

//==============================================================================
void BatchComponent::paint (juce::Graphics& g)
{
    g.fillAll (Colours::headerBg);
    g.setFont (Fonts::bold (11.5f));
    g.setColour (Colours::textDim);
    for (auto& [c, text] : captions)
        g.drawText (text, c->getX(), c->getY() - 17, 300, 14, juce::Justification::left);

    g.setFont (Fonts::regular (12.5f));
    g.setColour (Colours::textDim);
    juce::String info = summary;
    if (info.isEmpty())
        info = juce::String (getNumRows()) + (getNumRows() == 1 ? " file" : " files");
    g.drawText (info, progress.getRight() + 12, progress.getY(), 200, progress.getHeight(), juce::Justification::centredLeft);
}

void BatchComponent::paintOverChildren (juce::Graphics& g)
{
    const juce::ScopedLock sl (itemLock);
    if (items.empty())
    {
        g.setColour (Colours::textFaint);
        g.setFont (Fonts::regular (14.0f));
        g.drawText ("Drop audio files or folders here", list.getBounds(), juce::Justification::centred);
    }
}

void BatchComponent::resized()
{
    auto r = getLocalBounds().reduced (16);

    // right column: settings
    auto side = r.removeFromRight (280);
    r.removeFromRight (16);

    auto bottom = r.removeFromBottom (32);
    startButton.setBounds (side.removeFromBottom (32));
    side.removeFromBottom (12);

    auto row = [&] (int h) { auto a = side.removeFromTop (h); side.removeFromTop (6); return a; };
    side.removeFromTop (18);
    {
        auto a = row (26);
        tempoToggle.setBounds (a.removeFromLeft (130));
        bpmEditor.setBounds (a.removeFromRight (90).withSizeKeepingCentre (90, 24));
    }
    smartToggle.setBounds (row (24));
    side.removeFromTop (22);
    keyBox.setBounds (row (28));
    side.removeFromTop (22);
    pitchSlider.setBounds (row (28));
    side.removeFromTop (22);
    engineBox.setBounds (row (28));
    formantToggle.setBounds (row (24));
    side.removeFromTop (22);
    formatBox.setBounds (row (28));
    normaliseToggle.setBounds (row (24));
    side.removeFromTop (22);
    {
        auto a = row (28);
        if (outputFolder != juce::File())
        {
            outputResetButton.setBounds (a.removeFromRight (58));
            a.removeFromRight (6);
        }
        outputButton.setBounds (a);
    }

    // left: list + buttons
    auto buttons = r.removeFromTop (30);
    for (auto* b : { &addFilesButton, &addFolderButton, &removeButton, &clearButton })
    {
        b->setBounds (buttons.removeFromLeft (b == &addFilesButton || b == &addFolderButton ? 110 : 80));
        buttons.removeFromLeft (6);
    }
    r.removeFromTop (8);
    r.removeFromBottom (10);
    list.setBounds (r);
    progress.setBounds (bottom.removeFromLeft (juce::jmax (100, bottom.getWidth() - 180)).withSizeKeepingCentre (bottom.getWidth() - 180, 18));
}

//==============================================================================
BatchWindow::BatchWindow (juce::AudioFormatManager& fm, juce::PropertiesFile& s)
    : juce::DocumentWindow ("Batch processing", Colours::headerBg, DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (content = new BatchComponent (fm, s), true);
    setResizable (true, false);
    setResizeLimits (760, 500, 4000, 4000);
}

void BatchWindow::closeButtonPressed()
{
    if (content->isBusy())
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Batch processing",
                                            "Processing is still running. Cancel it and close the window?", "Cancel and close", "Keep running",
                                            this, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<BatchWindow> (this)] (int r)
                                            {
                                                if (safe != nullptr && r == 1) { safe->getContent().cancel(); safe->setVisible (false); }
                                            }));
        return;
    }
    setVisible (false);
}

} // namespace re100r
