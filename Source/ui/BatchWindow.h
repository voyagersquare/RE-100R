#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include "Theme.h"
#include "dsp/Batch.h"

namespace re100r
{

/** Batch processing: many files to one tempo and key. Runs on its own thread; the window can stay open
    while the main editor is used. */
class BatchComponent final : public juce::Component,
                             public juce::FileDragAndDropTarget,
                             private juce::ListBoxModel,
                             private juce::Thread,
                             private juce::Timer
{
public:
    BatchComponent (juce::AudioFormatManager& formats, juce::PropertiesFile& settings);
    ~BatchComponent() override;

    void addFiles (const juce::Array<juce::File>&);
    void setDefaults (double bpm, EngineType engine);
    bool isBusy() const { return isThreadRunning(); }
    void cancel()       { signalThreadShouldExit(); }

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    struct Item
    {
        juce::File file;
        juce::String status;
        bool done = false, failed = false;
    };

    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void deleteKeyPressed (int) override { removeSelected(); }
    void run() override;
    void timerCallback() override;

    void start();
    void removeSelected();
    void chooseFiles();
    void chooseFolder();
    void chooseOutput();
    void updateControls();
    BatchSettings collectSettings() const;
    bool isAudioFile (const juce::File&) const;
    void saveDefaults();

    juce::AudioFormatManager& formats;
    juce::PropertiesFile& settings;

    juce::CriticalSection itemLock;
    std::vector<Item> items;
    BatchSettings running;
    std::atomic<int> currentItem { -1 };
    std::atomic<double> currentProgress { 0.0 };
    juce::File outputFolder;

    juce::ListBox list { "files", this };
    juce::TextButton addFilesButton { "Add files..." }, addFolderButton { "Add folder..." },
                     removeButton { "Remove" }, clearButton { "Clear" };

    juce::ToggleButton tempoToggle { "Match tempo" }, smartToggle { "Smart (half / double time)" };
    juce::Label bpmEditor;
    juce::ComboBox keyBox, engineBox, formatBox;
    juce::Slider pitchSlider;
    juce::ToggleButton formantToggle { "Keep formants" }, normaliseToggle { "Normalise -0.3 dBFS" };
    juce::TextButton outputButton { "Next to source files" }, outputResetButton { "Reset" };
    juce::TextButton startButton { "Start" };
    double progressValue = 0.0;
    juce::ProgressBar progress { progressValue };
    juce::String summary;

    std::vector<std::pair<juce::Component*, juce::String>> captions;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BatchComponent)
};

class BatchWindow final : public juce::DocumentWindow
{
public:
    BatchWindow (juce::AudioFormatManager& formats, juce::PropertiesFile& settings);
    void closeButtonPressed() override;
    BatchComponent& getContent() { return *content; }

private:
    BatchComponent* content;
};

} // namespace re100r
