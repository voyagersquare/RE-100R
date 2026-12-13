#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "MainComponent.h"

namespace re100r
{

/** RE-100R as a VST3 instrument: the complete application (MainComponent in plugin mode) lives inside the
    processor, so the session survives closing the editor; the audio is rendered in sync with the DAW. */
class PluginProcessor final : public juce::AudioProcessor
{
public:
    PluginProcessor();
    ~PluginProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                         { return true; }

    const juce::String getName() const override             { return JucePlugin_Name; }
    bool acceptsMidi() const override                       { return true; }
    bool producesMidi() const override                      { return false; }
    bool isMidiEffect() const override                      { return false; }
    double getTailLengthSeconds() const override            { return 0.0; }

    int getNumPrograms() override                           { return 1; }
    int getCurrentProgram() override                        { return 0; }
    void setCurrentProgram (int) override                   {}
    const juce::String getProgramName (int) override        { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    //==============================================================================
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    MainComponent& getUI() noexcept                         { return *ui; }
    juce::Point<int> editorSize { 0, 0 };

private:
    struct ThemeHolder;
    juce::SharedResourcePointer<ThemeHolder> theme;

    PluginBridge bridge;
    std::unique_ptr<MainComponent> ui;
    AudioEngine* engine = nullptr;

    juce::CriticalSection stateLock;
    juce::String cachedState;
    bool hostWasPlaying = false;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginProcessor)
};

} // namespace re100r
