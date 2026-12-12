#include "AudioEngine.h"

#include <cmath>

namespace re100r
{

namespace
{
    void resampleBuffer (const juce::AudioBuffer<float>& in, double inRate, double outRate, juce::AudioBuffer<float>& out)
    {
        if (in.getNumSamples() == 0 || std::abs (inRate - outRate) < 0.5)
        {
            out.makeCopyOf (in);
            return;
        }

        const double ratio = inRate / outRate;   // input samples per output sample
        const int outLen = (int) std::ceil (in.getNumSamples() / ratio);
        out.setSize (in.getNumChannels(), outLen, false, true, false);

        for (int c = 0; c < in.getNumChannels(); ++c)
        {
            juce::WindowedSincInterpolator interp;
            interp.process (ratio, in.getReadPointer (c), out.getWritePointer (c), outLen, in.getNumSamples(), 0);
        }
    }

    float peakOf (const float* d, int n) noexcept
    {
        auto r = juce::FloatVectorOperations::findMinAndMax (d, n);
        return std::max (std::abs (r.getStart()), std::abs (r.getEnd()));
    }

    void storeMax (std::atomic<float>& a, float v) noexcept
    {
        float prev = a.load();
        while (v > prev && ! a.compare_exchange_weak (prev, v)) {}
    }
}

//==============================================================================
AudioEngine::AudioEngine()
{
    formatManager.registerBasicFormats();
    rebuildEngine();
    deviceManager.addAudioCallback (this);
}

AudioEngine::~AudioEngine()
{
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
}

//==============================================================================
bool AudioEngine::decodeFile (juce::AudioFormatManager& fm, const juce::File& file, juce::AudioBuffer<float>& out,
                              double& sampleRate, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Unsupported or damaged audio file: " + file.getFileName();
        return false;
    }

    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > (juce::int64) std::numeric_limits<int>::max() / 2)
    {
        error = "The file is empty or too long.";
        return false;
    }

    const int channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
    out.setSize (channels, (int) reader->lengthInSamples);
    reader->read (&out, 0, (int) reader->lengthInSamples, 0, true, channels > 1);
    sampleRate = reader->sampleRate;
    return true;
}

void AudioEngine::setSource (juce::AudioBuffer<float>&& buffer, double sampleRate)
{
    pause();

    juce::AudioBuffer<float> resampled;
    resampleBuffer (buffer, sampleRate, deviceRate.load(), resampled);

    {
        const juce::SpinLock::ScopedLockType sl (stateLock);
        source = std::move (buffer);
        sourceRate = sampleRate;
        playback = std::move (resampled);
        rebuildEngine();
        outPos = 0;
    }

    sourcePosition.store (0.0);
    pendingSeek.store (0.0);
    needsStart.store (true);
}

void AudioEngine::rebuildPlaybackBuffer()
{
    resampleBuffer (source, sourceRate, deviceRate.load(), playback);
}

void AudioEngine::rebuildEngine()
{
    const int ch = std::max (1, source.getNumChannels());
    engine = StretchEngine::create (engineType);
    engine->prepare (ch, deviceRate.load(), maxBlock, true);
    {
        const juce::SpinLock::ScopedLockType pl (paramLock);
        engine->setParams (pendingParams);
    }
    renderBuffer.setSize (ch, maxBlock, false, true, false);
    monoScratch.assign ((size_t) maxBlock * 4 + 16, 0.0f);
    needsStart.store (true);
}

//==============================================================================
void AudioEngine::setWarpMap (const WarpMap& map)
{
    {
        const juce::SpinLock::ScopedLockType wl (warpLock);
        pendingWarp.assign (map);
    }
    warpVersion.fetch_add (1);
}

void AudioEngine::setSpeed (double s)                { speed.store (juce::jlimit (0.05, 20.0, s)); }

void AudioEngine::setParams (const StretchParams& p)
{
    const juce::SpinLock::ScopedLockType pl (paramLock);
    pendingParams = p;
    paramsChanged.store (true);
}

void AudioEngine::setEngineType (EngineType t)
{
    if (t == engineType)
        return;

    // build the new engine outside the lock, then swap
    const int ch = std::max (1, source.getNumChannels());
    auto e = StretchEngine::create (t);
    e->prepare (ch, deviceRate.load(), maxBlock, true);
    {
        const juce::SpinLock::ScopedLockType pl (paramLock);
        e->setParams (pendingParams);
    }

    {
        const juce::SpinLock::ScopedLockType sl (stateLock);
        std::swap (engine, e);
        engineType = t;
    }
    needsStart.store (true);
    // the old engine is destroyed here, on the message thread
}

void AudioEngine::setLoop (bool enabled, double startSrc, double endSrc)
{
    loopStart.store (startSrc);
    loopEnd.store (endSrc);
    loopEnabled.store (enabled);
}

//==============================================================================
void AudioEngine::play()
{
    if (! hasSource())
        return;
    const double len = getSourceLengthSeconds();
    if (sourcePosition.load() >= len - 0.01)
        seekToSource (0.0);
    needsStart.store (true);
    playing.store (true);
}

void AudioEngine::pause()   { playing.store (false); }

void AudioEngine::stop()
{
    playing.store (false);
    seekToSource (loopEnabled.load() && loopEnd.load() > loopStart.load() ? loopStart.load() : 0.0);
}

void AudioEngine::seekToSource (double srcSeconds)
{
    srcSeconds = juce::jlimit (0.0, getSourceLengthSeconds(), srcSeconds);
    sourcePosition.store (srcSeconds);
    pendingSeek.store (srcSeconds);
}

AudioEngine::Levels AudioEngine::getAndResetPeaks() noexcept
{
    return { peakInL.exchange (0.0f), peakInR.exchange (0.0f), peakOutL.exchange (0.0f), peakOutR.exchange (0.0f) };
}

//==============================================================================
void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const double newRate = device->getCurrentSampleRate();
    const int newBlock = std::max (512, device->getCurrentBufferSizeSamples());

    const juce::SpinLock::ScopedLockType sl (stateLock);
    const bool rateChanged = std::abs (newRate - deviceRate.load()) > 0.5;
    deviceRate.store (newRate);
    maxBlock = std::min (newBlock, 4096);
    if (rateChanged)
        rebuildPlaybackBuffer();
    rebuildEngine();
    pendingSeek.store (sourcePosition.load());
}

void AudioEngine::audioDeviceStopped() {}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputs, int numOut,
                                                     int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < numOut; ++c)
        if (outputs[c] != nullptr)
            juce::FloatVectorOperations::clear (outputs[c], numSamples);

    const juce::SpinLock::ScopedTryLockType sl (stateLock);
    if (! sl.isLocked() || engine == nullptr || playback.getNumSamples() == 0)
        return;

    const double rate = deviceRate.load();

    // ---- pick up warp map / tempo changes, keeping the current source position
    {
        const uint32_t v = warpVersion.load();
        const double newSpeed = speed.load();
        if (v != activeWarpVersion || newSpeed != activeSpeed)
        {
            const juce::SpinLock::ScopedTryLockType wl (warpLock);
            if (wl.isLocked())
            {
                const auto oldMap = TimeMap::fromSnapshot (activeWarp, activeSpeed, rate, rate);
                const double s = oldMap.srcSampleAt ((double) outPos);
                if (v != activeWarpVersion)
                {
                    activeWarp = pendingWarp;
                    activeWarpVersion = v;
                }
                activeSpeed = newSpeed;
                const auto newMap = TimeMap::fromSnapshot (activeWarp, activeSpeed, rate, rate);
                outPos = (int64_t) std::llround (newMap.outSampleForSource (s));
            }
        }
    }

    const auto map = TimeMap::fromSnapshot (activeWarp, activeSpeed, rate, rate);

    if (paramsChanged.load())
    {
        const juce::SpinLock::ScopedTryLockType pl (paramLock);
        if (pl.isLocked())
        {
            engine->setParams (pendingParams);
            paramsChanged.store (false);
        }
    }

    const double seek = pendingSeek.exchange (-1.0);
    if (seek >= 0.0)
    {
        outPos = (int64_t) std::llround (map.outSampleForSource (seek * rate));
        needsStart.store (true);
    }

    if (! playing.load())
        return;

    const float gain = outputGain.load();
    const int ch = renderBuffer.getNumChannels();
    int done = 0;

    while (done < numSamples)
    {
        const int64_t endOut = (int64_t) std::llround (map.totalOutputSamples());
        const bool region = loopEnabled.load() && loopEnd.load() > loopStart.load() + 0.01;
        const int64_t loopStartOut = region ? (int64_t) std::llround (map.outSampleForSource (loopStart.load() * rate)) : 0;
        const int64_t boundary = region ? std::min (endOut, (int64_t) std::llround (map.outSampleForSource (loopEnd.load() * rate)))
                                        : endOut;

        if (outPos >= boundary || outPos < 0)
        {
            if (loopEnabled.load())
            {
                outPos = loopStartOut;
                needsStart.store (true);
            }
            else
            {
                playing.store (false);
                outPos = endOut;
                break;
            }
        }

        const int n = (int) std::min<int64_t> ({ (int64_t) std::min (maxBlock, numSamples - done), boundary - outPos });
        if (n <= 0)
            break;

        SourceAudio src { playback.getArrayOfReadPointers(), playback.getNumChannels(), playback.getNumSamples() };
        const bool byp = bypass.load();

        if (byp)
        {
            // original audio at 1:1 from the current source position
            const auto s = (int64_t) std::llround (map.srcSampleAt ((double) outPos));
            for (int c = 0; c < ch; ++c)
                src.copy (c, s, renderBuffer.getWritePointer (c), n);
            meterInput (map, n);
            outPos = std::max (outPos + 1, (int64_t) std::llround (map.outSampleForSource ((double) (s + n))));
            wasBypassed = true;
        }
        else
        {
            if (wasBypassed || needsStart.exchange (false))
            {
                engine->start (src, map, outPos);
                wasBypassed = false;
            }
            engine->render (src, map, outPos, renderBuffer.getArrayOfWritePointers(), n);
            meterInput (map, n);
            outPos += n;
        }

        // ---- output: gain, routing (mono -> both sides), metering, analyser
        renderBuffer.applyGain (0, n, gain);
        for (int c = 0; c < numOut; ++c)
            if (outputs[c] != nullptr)
                juce::FloatVectorOperations::copy (outputs[c] + done, renderBuffer.getReadPointer (std::min (c, ch - 1)), n);

        storeMax (peakOutL, peakOf (renderBuffer.getReadPointer (0), n));
        storeMax (peakOutR, peakOf (renderBuffer.getReadPointer (std::min (1, ch - 1)), n));

        float* mono = monoScratch.data();
        juce::FloatVectorOperations::copy (mono, renderBuffer.getReadPointer (0), n);
        if (ch > 1)
        {
            juce::FloatVectorOperations::add (mono, renderBuffer.getReadPointer (1), n);
            juce::FloatVectorOperations::multiply (mono, 0.5f, n);
        }
        outFifo.push (mono, n);

        done += n;
    }

    sourcePosition.store (juce::jlimit (0.0, (double) playback.getNumSamples(), map.srcSampleAt ((double) outPos)) / rate);
}

void AudioEngine::meterInput (const TimeMap& map, int numSamples)
{
    // the source audio the engine is currently consuming (pre-stretch, pre-pitch)
    const auto cursor = (int64_t) std::llround (map.srcSampleAt ((double) outPos));
    const int n = std::min (numSamples, (int) monoScratch.size() / 2);
    float* tmp = monoScratch.data() + monoScratch.size() / 2;

    SourceAudio src { playback.getArrayOfReadPointers(), playback.getNumChannels(), playback.getNumSamples() };
    src.copy (0, cursor, tmp, n);
    storeMax (peakInL, peakOf (tmp, n));
    if (playback.getNumChannels() > 1)
    {
        float* tmp2 = monoScratch.data();
        src.copy (1, cursor, tmp2, n);
        storeMax (peakInR, peakOf (tmp2, n));
        juce::FloatVectorOperations::add (tmp, tmp2, n);
        juce::FloatVectorOperations::multiply (tmp, 0.5f, n);
    }
    else
    {
        storeMax (peakInR, peakOf (tmp, n));
    }
    inFifo.push (tmp, n);
}

} // namespace re100r
