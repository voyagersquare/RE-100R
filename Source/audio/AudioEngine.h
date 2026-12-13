#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "dsp/StretchEngines.h"
#include "dsp/WarpMap.h"
#include "dsp/EditRegion.h"

#include <atomic>

namespace re100r
{

/** Lock-free single-producer/single-consumer sample FIFO (audio -> UI) for the analyser. */
class SampleFifo
{
public:
    explicit SampleFifo (int size = 1 << 15) : fifo (size), data ((size_t) size, 0.0f) {}

    void push (const float* samples, int n) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 > 0) std::copy (samples, samples + n1, data.begin() + s1);
        if (n2 > 0) std::copy (samples + n1, samples + n1 + n2, data.begin() + s2);
        fifo.finishedWrite (n1 + n2);
    }

    int pull (float* dest, int maxN) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (maxN, s1, n1, s2, n2);
        if (n1 > 0) std::copy (data.begin() + s1, data.begin() + s1 + n1, dest);
        if (n2 > 0) std::copy (data.begin() + s2, data.begin() + s2 + n2, dest + n1);
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }

private:
    juce::AbstractFifo fifo;
    std::vector<float> data;
};

/** Owns the audio device, the loaded audio and the live time-stretch engine.
    The canonical transport position is a SOURCE position, so editing warp markers or the tempo
    while playing never makes the audio jump - only the playhead moves on the timeline. */
class AudioEngine : public juce::AudioIODeviceCallback
{
public:
    /** openDevice = false: no audio device is used (the VST3 plugin drives process() itself). */
    explicit AudioEngine (bool openDevice = true);
    ~AudioEngine() override;

    juce::AudioDeviceManager& getDeviceManager() noexcept { return deviceManager; }
    juce::AudioFormatManager& getFormatManager() noexcept { return formatManager; }

    //============================================================================== file
    /** Decodes a file (call from a background thread). */
    static bool decodeFile (juce::AudioFormatManager&, const juce::File&, juce::AudioBuffer<float>& out,
                            double& sampleRate, juce::String& error);
    /** Installs decoded audio (message thread). */
    void setSource (juce::AudioBuffer<float>&& buffer, double sampleRate);
    bool hasSource() const noexcept                         { return source.getNumSamples() > 0; }
    const juce::AudioBuffer<float>& getSource() const noexcept { return source; }
    double getSourceSampleRate() const noexcept             { return sourceRate; }
    double getSourceLengthSeconds() const noexcept          { return sourceRate > 0 ? source.getNumSamples() / sourceRate : 0.0; }

    //============================================================================== state (message thread)
    void setWarpMap (const WarpMap&);
    void setSpeed (double speed);
    void setParams (const StretchParams&);
    void setEngineType (EngineType);
    EngineType getEngineType() const noexcept               { return engineType; }
    void setOutputGainDb (float db)                         { outputGain.store (juce::Decibels::decibelsToGain (db)); }
    void setBypass (bool b)                                 { bypass.store (b); }
    void setLoop (bool enabled, double startSrcSeconds, double endSrcSeconds);
    /** Trim (source seconds) + fades (output seconds) for playback. */
    void setEditRegion (const EditRegion&);
    /** Metronome on the beat grid: grid lines at gridOffset + k * 60/sourceBpm on the warped timeline. */
    void setMetronome (bool enabled, float volumeDb);
    void setGrid (double sourceBpm, double gridOffset);

    //============================================================================== transport
    void play();
    void pause();
    void stop();
    bool isPlaying() const noexcept                         { return playing.load() || hostPlaying.load(); }
    void seekToSource (double srcSeconds);
    double getSourcePosition() const noexcept               { return sourcePosition.load(); }

    //============================================================================== metering
    struct Levels { float inL = 0, inR = 0, outL = 0, outR = 0; };
    Levels getAndResetPeaks() noexcept;
    SampleFifo& getOutputFifo() noexcept                    { return outFifo; }
    SampleFifo& getInputFifo() noexcept                     { return inFifo; }
    double getDeviceSampleRate() const noexcept             { return deviceRate.load(); }
    float getCpuLoad() const noexcept                       { return (float) deviceManager.getCpuUsage(); }

    //============================================================================== DAW sync (plugin)
    /** Host transport for one block. The audio's downbeat (grid offset) is placed at startPpq and the
        tempo follows the host: the stretch ratio is hostBpm / source BPM. */
    struct HostSync
    {
        double ppq = 0.0;          // host position (quarter notes) at the first sample of the block
        double bpm = 120.0;        // host tempo
        double startPpq = 0.0;     // where bar 1 of the audio sits on the host timeline (startOnPlay == false)
        double barPpq = 4.0;       // quarter notes per bar (time signature)
        /** true: when the host starts, the audio starts from the plugin's playhead, its bar on the host's
            bar (the next bar line if the host starts in the middle of a bar); startPpq is ignored. */
        bool startOnPlay = false;
    };
    void setHostSyncEnabled (bool e) noexcept               { hostSyncEnabled.store (e); }
    bool isHostSyncEnabled() const noexcept                 { return hostSyncEnabled.load(); }
    /** True while the host transport is playing and drives the playback. */
    bool isHostDriven() const noexcept                      { return hostPlaying.load(); }
    void setHostTempo (double bpm) noexcept                 { hostBpm.store (bpm); }
    void setHostStartBar (int bar) noexcept                 { hostStartBar.store (std::max (1, bar)); }
    void setHostStartOnPlay (bool b) noexcept               { hostStartOnPlay.store (b); }
    bool getHostStartOnPlay() const noexcept                { return hostStartOnPlay.load(); }
    int getHostStartBar() const noexcept                    { return hostStartBar.load(); }
    double getHostTempo() const noexcept                    { return hostBpm.load(); }
    double getSourceBpm() const noexcept                    { return gridBpm.load(); }

    /** Prepares for a sample rate / maximum block size (device start, or the plugin's prepareToPlay). */
    void prepare (double sampleRate, int maxBlockSize);
    /** Renders one block. host == nullptr: the engine's own transport (play / pause / seek);
        otherwise the position and tempo come from the host (sample-accurate, follows host jumps and loops). */
    void process (float* const* outputs, int numOut, int numSamples, const HostSync* host);

    // juce::AudioIODeviceCallback (public so the CLI test can drive the engine without hardware)
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputs, int numOut,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

private:

    void rebuildPlaybackBuffer();      // resample source to device rate (holds stateLock)
    void rebuildEngine();              // (holds stateLock)
    void renderSegment (float* const* out, int numSamples, const TimeMap&);
    void meterInput (const TimeMap&, int numSamples);
    void addClicks (float* const* outputs, int numOut, int offset, int n, int64_t o0, int64_t o1, const TimeMap&);

    juce::AudioDeviceManager deviceManager;
    juce::AudioFormatManager formatManager;

    // ---- shared state guarded by stateLock (audio thread only try-locks)
    juce::SpinLock stateLock;
    juce::AudioBuffer<float> source, playback;
    double sourceRate = 44100.0;
    std::unique_ptr<StretchEngine> engine;
    EngineType engineType = EngineType::rubberBandR3;
    int maxBlock = 2048;

    // ---- warp map hand-over
    juce::SpinLock warpLock;
    WarpSnapshot pendingWarp, activeWarp;
    std::atomic<uint32_t> warpVersion { 0 };
    uint32_t activeWarpVersion = 0;

    std::atomic<double> speed { 1.0 }, deviceRate { 44100.0 };
    double activeSpeed = 1.0;

    juce::SpinLock paramLock;
    StretchParams pendingParams;
    std::atomic<bool> paramsChanged { false };

    std::atomic<float> outputGain { 1.0f };
    std::atomic<bool>  bypass { false }, playing { false }, needsStart { true };
    std::atomic<double> sourcePosition { 0.0 }, pendingSeek { -1.0 };
    std::atomic<bool>  loopEnabled { false };
    std::atomic<double> loopStart { 0.0 }, loopEnd { 0.0 };
    std::atomic<double> trimStart { 0.0 }, trimEnd { -1.0 }, fadeIn { 0.0 }, fadeOut { 0.0 };
    std::atomic<bool>   clickOn { false };
    std::atomic<float>  clickGain { 0.25f };
    std::atomic<double> gridBpm { 0.0 }, gridOffset { 0.0 };
    std::atomic<bool>   hostSyncEnabled { true }, hostPlaying { false };
    std::atomic<double> hostBpm { 0.0 };
    std::atomic<int>    hostStartBar { 1 };
    std::atomic<bool>   hostStartOnPlay { true };
    const bool usesDevice;

    // ---- audio thread
    int64_t outPos = 0;
    bool wasBypassed = false;
    bool wasHostDriven = false;
    double hostAnchorPpq = 0.0, hostPlayStartSrc = 0.0;
    int clickLeft = 0;
    double clickPhase = 0.0, clickInc = 0.0, clickEnv = 0.0, clickDecay = 0.0;
    juce::AudioBuffer<float> renderBuffer;
    std::vector<float> monoScratch;

    std::atomic<float> peakInL { 0 }, peakInR { 0 }, peakOutL { 0 }, peakOutR { 0 };
    SampleFifo outFifo, inFifo;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};

} // namespace re100r
