#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "audio/AudioEngine.h"
#include "dsp/Analysis.h"
#include "ui/Controls.h"
#include "ui/LevelMeter.h"
#include "ui/SpectrumView.h"
#include "ui/WarpView.h"

namespace re100r
{

class MainComponent final : public juce::Component,
                            public juce::FileDragAndDropTarget,
                            private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    void loadFile (const juce::File&);

private:
    void timerCallback() override;

    void openFileDialog();
    void exportDialog();
    void startExport (const juce::File&, int formatId);
    void showSettings();
    void showHelp();

    void togglePlay();
    void markersEdited (bool commit);
    void pushUndo();
    void undo();
    void redo();
    void updateUndoButtons();

    void setSourceBpm (double bpm);
    void setSpeedFromTempoKnob();
    void updateBpmBoxes();
    void updateStretchParams();
    void updateLoop();
    void saveSettings();

    // ---- model
    std::unique_ptr<juce::PropertiesFile> settings;
    AudioEngine engine;
    WarpMap warpMap;
    PeakCache peaks;
    AnalysisResult analysis;
    juce::File currentFile;
    double sourceBpm = 120.0;
    bool bpmDetected = false;
    double speed = 1.0;
    bool loopOn = false;
    double loopStartSrc = 0.0, loopEndSrc = 0.0;
    bool normaliseExport = false;
    juce::String status;
    std::vector<std::vector<WarpMarker>> undoStack, redoStack;
    std::vector<WarpMarker> lastCommitted;
    juce::ThreadPool pool { 2 };
    std::atomic<int> loadGeneration { 0 };
    bool loading = false;

    // ---- header
    juce::Rectangle<int> logoArea;
    bool compactLogo = false;
    std::vector<int> separators;
    IconButton undoButton { IconButton::Icon::undo, "Undo (Ctrl+Z)" };
    IconButton redoButton { IconButton::Icon::redo, "Redo (Ctrl+Y)" };
    juce::TextButton openButton { "Open" }, exportButton { "Export" };
    IconButton playButton { IconButton::Icon::play, "Play / Pause (Space)" };
    IconButton stopButton { IconButton::Icon::stop, "Stop and return (Enter)" };
    IconButton loopButton { IconButton::Icon::loop, "Loop (L) - drag in the ruler to set a region", true };
    juce::TextButton bypassButton { "Bypass" };
    Knob tempoKnob, pitchKnob, formantKnob, gainKnob;
    PillToggle keepFormants { "KEEP" };
    ValueBox srcBpmBox { "SOURCE BPM", "Tempo of the original audio (double-click to edit)" };
    ValueBox targetBpmBox { "TARGET BPM", "Playback tempo (double-click to edit)" };
    juce::ComboBox engineBox;
    juce::TextButton metersButton { "Meters" }, settingsButton { "Settings" }, helpButton { "?" };

    // ---- body
    WarpView warpView;
    SpectrumView spectrum;
    LevelMeter meter;
    juce::Rectangle<int> footerArea;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace re100r
