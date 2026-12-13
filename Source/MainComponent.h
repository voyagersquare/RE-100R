#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "audio/AudioEngine.h"
#include "dsp/Analysis.h"
#include "dsp/OfflineRenderer.h"
#include "Project.h"
#include "ui/BatchWindow.h"
#include "ui/Controls.h"
#include "ui/LevelMeter.h"
#include "ui/SpectrumView.h"
#include "ui/WarpView.h"

#include <optional>

namespace re100r
{

class WavRenderJob;

/** Links to the VST3 plugin (null in the standalone application). */
struct PluginBridge
{
    juce::RangedAudioParameter* pitch = nullptr;
    juce::RangedAudioParameter* formant = nullptr;
    juce::RangedAudioParameter* gain = nullptr;
};

class MainComponent final : public juce::Component,
                            public juce::FileDragAndDropTarget,
                            private juce::Timer
{
public:
    /** plugin == nullptr: standalone application with its own audio device. */
    explicit MainComponent (PluginBridge* plugin = nullptr);
    ~MainComponent() override;

    bool isPlugin() const noexcept                 { return plugin != nullptr; }
    AudioEngine& getEngine() noexcept              { return engine; }

    /** Whole session as JSON (plugin state in the DAW project); empty when nothing is loaded. Message thread. */
    juce::String getStateJson() const;
    /** Restores a session saved with getStateJson() (loads the audio in the background). Message thread. */
    void restoreStateJson (const juce::String&);
    /** Plugin: called (message thread) whenever the session changed, with the new JSON. */
    std::function<void (const juce::String&)> onStateChanged;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    /** Opens an audio file or a .re100r project (asks about unsaved changes first). */
    void openFile (const juce::File&);
    /** Called when the window wants to close: asks about unsaved changes, then quits. */
    void requestQuit();

    /** Window title changes (project name + unsaved marker). */
    std::function<void (const juce::String&)> onTitleChanged;

private:
    void timerCallback() override;

    //============================================================================== files & project
    void showFileMenu();
    void openFileDialog();
    void loadAudio (const juce::File&, std::optional<ProjectState> state);
    void loadProject (const juce::File&);
    void openProjectState (const ProjectState&, const juce::File& projectFileOrNone);
    void applyProjectState (const ProjectState&);
    ProjectState captureProjectState() const;
    void saveProject (std::function<void (bool)> done = {});
    void saveProjectAs (std::function<void (bool)> done = {});
    bool writeProject (const juce::File&);
    void confirmDiscard (std::function<void()> then);
    void setDirty (bool);
    void updateTitle();
    void showBatch();

    void exportDialog();
    void startExport (const juce::File&, ExportFormat);
    void showSettings();
    void showHelp();

    //============================================================================== editing
    void togglePlay();
    void markersEdited (bool commit);
    void pushUndo();
    void undo();
    void redo();
    void updateUndoButtons();
    void resetUndo();

    void autoWarp (int subdivisions, double strength);
    void showAutoWarpMenu();
    void showTrimMenu();
    void showFadeMenu();
    void showKeyMenu();
    void setReversed (bool);
    void setGridOffset (double);
    void editRegionChanged (const EditRegion&, bool commit);

    MusicalKey sourceKey() const;
    void updateKeyBox();
    void setSourceBpm (double bpm);
    void setSpeedFromTempoKnob();
    void updateBpmBoxes();
    void updateStretchParams();
    void updateLoop();
    void updateMetronome();
    void saveSettings();

    // plugin
    void showPluginMenu();
    void askStartBar();
    void showStartMenu();
    void setHostSync (bool);
    void updateSyncControls();
    void pluginTimer();

    // plugin: "Drag WAV" (render the processed audio, drag the file into the DAW)
    juce::String exportBaseName() const;
    RenderSettings currentRenderSettings() const;
    juce::String wavRenderKey() const;
    juce::File wavFileForKey (const juce::String& key) const;
    enum class WavRender { automatic, now, newTake };
    void renderWav (WavRender);
    void cancelWavRender();
    void updateDragWav();
    void showDragWavMenu();

    //============================================================================== model
    PluginBridge* const plugin;
    std::unique_ptr<juce::PropertiesFile> settings;
    AudioEngine engine;
    WarpMap warpMap;
    PeakCache peaks;
    AnalysisResult analysis;
    juce::File currentFile, projectFile;
    bool dirty = false;
    double sourceBpm = 120.0, gridOffset = 0.0;
    bool bpmDetected = false;
    MusicalKey keyOverride;
    double speed = 1.0;
    bool loopOn = false;
    double loopStartSrc = 0.0, loopEndSrc = 0.0;
    EditRegion edit;
    bool reversed = false;
    bool normaliseExport = false;
    int autoWarpSubdiv = 2;
    double autoWarpStrength = 1.0;
    juce::String status;
    std::vector<std::vector<WarpMarker>> undoStack, redoStack;
    std::vector<WarpMarker> lastCommitted;
    juce::ThreadPool pool { 2 };
    std::atomic<int> loadGeneration { 0 };
    bool loading = false;
    bool applyingState = false;
    std::unique_ptr<BatchWindow> batchWindow;
    bool hostSync = true;
    int startBar = 1;
    bool startOnPlay = true;
    std::optional<ProjectState> stateBeingLoaded;
    juce::String lastStateJson, restoredJson;
    double lastParam[3] { 1.0e9, 1.0e9, 1.0e9 };
    int timerTicks = 0;
    std::unique_ptr<WavRenderJob> wavJob;
    juce::String renderedKey, failedKey, pendingKey;
    juce::File renderedFile;
    double pendingSince = 0.0;
    bool autoRenderWav = true;

    //============================================================================== header
    juce::Rectangle<int> logoArea;
    bool compactLogo = false;
    std::vector<int> separators;
    IconButton undoButton { IconButton::Icon::undo, "Undo (Ctrl+Z)" };
    IconButton redoButton { IconButton::Icon::redo, "Redo (Ctrl+Y)" };
    juce::TextButton fileButton { "File" }, exportButton { "Export" };
    DragWavButton dragWav;
    IconButton reRenderButton { IconButton::Icon::refresh, "Render again (Ctrl+E) - a new WAV with all changes since the last render" };
    IconButton playButton { IconButton::Icon::play, "Play / Pause (Space)" };
    IconButton stopButton { IconButton::Icon::stop, "Stop and return (Enter)" };
    IconButton loopButton { IconButton::Icon::loop, "Loop (L) - drag in the ruler to set a region", true };
    juce::TextButton bypassButton { "Bypass" };
    Knob tempoKnob, pitchKnob, formantKnob, gainKnob;
    PillToggle keepFormants { "KEEP" };
    ValueBox srcBpmBox { "SOURCE BPM", "Tempo of the original audio (double-click to edit)" };
    ValueBox targetBpmBox { "TARGET BPM", "Playback tempo (double-click to edit)" };
    ClickBox keyBox { "KEY", "Detected key and the key after pitch shifting - click to transpose to another key" };
    juce::ComboBox engineBox;
    juce::TextButton metersButton { "Meters" }, settingsButton { "Settings" }, helpButton { "?" };

    //============================================================================== tool strip
    juce::Rectangle<int> stripArea;
    std::vector<int> stripSeparators;
    juce::TextButton autoWarpButton { "Auto-Warp" }, autoWarpOptions;
    PillToggle clickToggle { "CLICK" };
    juce::Slider clickVolume;
    PillToggle reverseToggle { "REVERSE" };
    juce::TextButton trimButton { "Trim" }, fadeButton { "Fades" }, gridButton { "Grid" };
    juce::TextButton halfBpmButton { ":2" }, doubleBpmButton { "x2" };
    PillToggle syncToggle { "DAW SYNC" };
    juce::TextButton startBarButton;
    juce::Rectangle<int> stripInfoArea;

    //============================================================================== body
    WarpView warpView;
    SpectrumView spectrum;
    LevelMeter meter;
    juce::Rectangle<int> footerArea;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace re100r
