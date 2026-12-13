#include "AudioEngine.h"

#include "dsp/AudioFileIO.h"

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
AudioEngine::AudioEngine (bool openDevice) : usesDevice (openDevice)
{
    formatManager.registerBasicFormats();
    rebuildEngine();
    if (usesDevice)
        deviceManager.addAudioCallback (this);
}

AudioEngine::~AudioEngine()
{
    if (usesDevice)
    {
        deviceManager.removeAudioCallback (this);
        deviceManager.closeAudioDevice();
    }
}

//==============================================================================
bool AudioEngine::decodeFile (juce::AudioFormatManager& fm, const juce::File& file, juce::AudioBuffer<float>& out,
                              double& sampleRate, juce::String& error)
{
    return readAudioFile (fm, file, out, sampleRate, error);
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

void AudioEngine::setEditRegion (const EditRegion& e)
{
    trimStart.store (e.trimStart);
    trimEnd.store (e.trimEnd);
    fadeIn.store (e.fadeIn);
    fadeOut.store (e.fadeOut);
}

void AudioEngine::setMetronome (bool enabled, float volumeDb)
{
    clickGain.store (juce::Decibels::decibelsToGain (volumeDb));
    clickOn.store (enabled);
}

void AudioEngine::setGrid (double bpm, double offset)
{
    gridOffset.store (offset);
    gridBpm.store (bpm);
}

//==============================================================================
void AudioEngine::play()
{
    if (! hasSource())
        return;
    const double len = getSourceLengthSeconds();
    const double t0 = juce::jlimit (0.0, len, trimStart.load());
    const double t1 = trimEnd.load() < 0.0 ? len : juce::jlimit (0.0, len, trimEnd.load());
    const double pos = sourcePosition.load();
    if (pos >= t1 - 0.01 || pos < t0)
        seekToSource (t0);
    needsStart.store (true);
    playing.store (true);
}

void AudioEngine::pause()   { playing.store (false); }

void AudioEngine::stop()
{
    playing.store (false);
    seekToSource (loopEnabled.load() && loopEnd.load() > loopStart.load() ? juce::jmax (trimStart.load(), loopStart.load())
                                                                          : trimStart.load());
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
    prepare (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
}

void AudioEngine::prepare (double newRate, int blockSize)
{
    const int newBlock = std::max (512, blockSize);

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
    process (outputs, numOut, numSamples, nullptr);
}

void AudioEngine::process (float* const* outputs, int numOut, int numSamples, const HostSync* host)
{
    for (int c = 0; c < numOut; ++c)
        if (outputs[c] != nullptr)
            juce::FloatVectorOperations::clear (outputs[c], numSamples);

    const juce::SpinLock::ScopedTryLockType sl (stateLock);
    if (! sl.isLocked() || engine == nullptr || playback.getNumSamples() == 0)
        return;

    const double rate = deviceRate.load();

    // DAW sync: tempo = host tempo / source tempo
    const double srcBpm = gridBpm.load();
    const bool synced = host != nullptr && srcBpm > 0.0 && host->bpm > 0.0;
    if (! synced && wasHostDriven)
    {
        // the host stopped: back to where its playback started (like a DAW's start marker)
        wasHostDriven = false;
        hostPlaying.store (false);
        sourcePosition.store (hostPlayStartSrc);
        pendingSeek.store (hostPlayStartSrc);
    }

    // ---- pick up warp map / tempo changes, keeping the current source position
    {
        const uint32_t v = warpVersion.load();
        const double newSpeed = synced ? juce::jlimit (0.05, 20.0, host->bpm / srcBpm) : speed.load();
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

    // output-timeline region: trim, loop
    struct Region { int64_t startOut, endOut, loopStartOut, boundary; bool loop; };
    auto regionFor = [&]
    {
        Region g;
        const double t0 = juce::jmax (0.0, trimStart.load());
        g.startOut = (int64_t) std::llround (map.outSampleForSource (t0 * rate));
        g.endOut = trimEnd.load() < 0.0 ? (int64_t) std::llround (map.totalOutputSamples())
                                        : (int64_t) std::llround (map.outSampleForSource (trimEnd.load() * rate));
        // loop on without a region = the whole (trimmed) audio loops
        g.loop = loopEnabled.load();
        const bool region = g.loop && loopEnd.load() > loopStart.load() + 0.01;
        g.loopStartOut = region ? std::max (g.startOut, (int64_t) std::llround (map.outSampleForSource (loopStart.load() * rate)))
                                : g.startOut;
        g.boundary = region ? std::min (g.endOut, (int64_t) std::llround (map.outSampleForSource (loopEnd.load() * rate)))
                            : g.endOut;
        if (g.loop && ! region && synced && host->barPpq > 0.0)
        {
            // with the DAW, the whole audio loops as whole bars from bar 1, so every pass stays on the DAW's grid
            const double beatOut = map.outSampleForWarped (60.0 / srcBpm);
            double from = map.outSampleForWarped (gridOffset.load());
            while (from < (double) g.startOut) from += beatOut * host->barPpq;
            const double bars = std::floor (((double) g.endOut - from) / (beatOut * host->barPpq) + 0.02);
            if (bars >= 1.0)
            {
                g.loopStartOut = (int64_t) std::llround (from);
                g.boundary = (int64_t) std::llround (from + bars * host->barPpq * beatOut);
            }
        }
        return g;
    };

    const double seek = pendingSeek.exchange (-1.0);
    if (synced)
    {
        // the host position decides where we are; a local seek is ignored while the host plays
        if (! wasHostDriven)
        {
            double startSrc = seek >= 0.0 ? seek : sourcePosition.load();
            const double srcLen = (double) playback.getNumSamples() / rate;
            const double endSrc = trimEnd.load() < 0.0 ? srcLen : std::min (srcLen, trimEnd.load());
            if (startSrc >= endSrc - 0.05 || startSrc < trimStart.load())
                startSrc = trimStart.load();     // the playhead sat at the end: start from the beginning
            hostPlayStartSrc = startSrc;
            if (host->startOnPlay && host->barPpq > 0.0)
            {
                // the bar of the audio under the plugin's playhead goes on the host's bar line
                const double w = map.outSampleForSource (startSrc * rate) / rate * map.speed;
                const double audioBeats = (w - gridOffset.load()) * srcBpm / 60.0;
                const double audioBar = std::max (0.0, std::floor (audioBeats / host->barPpq + 1.0e-6));   // a pickup before bar 1 is skipped
                const double b = host->ppq / host->barPpq;
                const double hostBar = std::abs (b - std::round (b)) < 0.02 ? std::round (b) : std::ceil (b);
                hostAnchorPpq = (hostBar - audioBar) * host->barPpq;
            }
        }
        const double startPpq = host->startOnPlay ? hostAnchorPpq : host->startPpq;
        const double warped = gridOffset.load() + (host->ppq - startPpq) * 60.0 / srcBpm;
        double desired = map.outSampleForWarped (warped);
        const auto g = regionFor();
        if (g.loop && g.boundary > g.loopStartOut && desired >= (double) g.loopStartOut)
            desired = (double) g.loopStartOut + std::fmod (desired - (double) g.loopStartOut, (double) (g.boundary - g.loopStartOut));
        const auto d = (int64_t) std::llround (desired);

        // a jump (host relocate, host loop, tempo change) restarts the stretcher exactly at the new spot;
        // the small rounding differences of a continuous transport are absorbed by the engines' drift lock
        if (! wasHostDriven || std::abs (d - outPos) > (int64_t) (0.02 * rate))
            needsStart.store (true);
        outPos = d;
        wasHostDriven = true;
        hostPlaying.store (true);
        playing.store (false);
    }
    else
    {
        if (seek >= 0.0)
        {
            outPos = (int64_t) std::llround (map.outSampleForSource (seek * rate));
            needsStart.store (true);
        }
        if (! playing.load())
            return;
    }

    const float gain = outputGain.load();
    const int ch = renderBuffer.getNumChannels();
    int done = 0;

    while (done < numSamples)
    {
        // trim region on the output timeline
        const auto g = regionFor();
        const int64_t startOut = g.startOut, endOut = g.endOut, loopStartOut = g.loopStartOut, boundary = g.boundary;

        if (synced && (outPos < startOut || (outPos >= endOut && ! g.loop)))
        {
            // host-driven: before the start / after the end of the audio there is silence, time keeps running
            const int64_t gap = outPos < startOut ? startOut - outPos : (int64_t) (numSamples - done);
            const int n = (int) std::min<int64_t> (gap, numSamples - done);
            outPos += n;
            done += n;
            needsStart.store (true);
            continue;
        }

        if (outPos >= boundary || outPos < startOut)
        {
            if (loopEnabled.load() || outPos < startOut)
            {
                outPos = loopStartOut >= boundary ? startOut : loopStartOut;
                needsStart.store (true);
                clickLeft = 0;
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
        const int64_t blockStart = outPos;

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

        // ---- fades (relative to the trim region), gain
        const double fi = fadeIn.load() * rate, fo = fadeOut.load() * rate;
        const double regionLen = (double) (endOut - startOut);
        const double step = (double) (outPos - blockStart) / (double) n;
        if ((fi > 0.5 && (double) (blockStart - startOut) < fi) || (fo > 0.5 && (double) (endOut - outPos) < fo))
        {
            for (int i = 0; i < n; ++i)
            {
                const float g = fadeGain ((double) (blockStart - startOut) + i * step, regionLen, fi, fo);
                for (int c = 0; c < ch; ++c)
                    renderBuffer.getWritePointer (c)[i] *= g;
            }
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

        if (clickOn.load())
            addClicks (outputs, numOut, done, n, blockStart, outPos, map);

        done += n;
    }

    sourcePosition.store (juce::jlimit (0.0, (double) playback.getNumSamples(), map.srcSampleAt ((double) outPos)) / rate);
}

void AudioEngine::addClicks (float* const* outputs, int numOut, int offset, int n, int64_t o0, int64_t o1, const TimeMap& map)
{
    const double bpm = gridBpm.load();
    const double rate = deviceRate.load();
    if (bpm <= 0.0 || o1 <= o0)
        return;

    const double beat = 60.0 / bpm;                 // warped seconds
    const double off = gridOffset.load();
    const float g = clickGain.load();
    const double step = (double) (o1 - o0) / (double) n;   // output samples per rendered sample (1 unless bypassed)

    // first beat at or after o0
    const double w0 = (double) o0 / rate * map.speed;
    auto k = (int64_t) std::ceil ((w0 - off) / beat - 1.0e-9);

    double nextBeatOut = map.outSampleForWarped (off + (double) k * beat);
    for (int i = 0; i < n; ++i)
    {
        const double o = (double) o0 + i * step;
        if (o >= nextBeatOut)
        {
            const bool accent = ((k % 4) + 4) % 4 == 0;
            clickInc = juce::MathConstants<double>::twoPi * (accent ? 1760.0 : 1320.0) / rate;
            clickPhase = 0.0;
            clickEnv = accent ? 1.0 : 0.6;
            clickDecay = std::exp (-1.0 / (0.007 * rate));
            clickLeft = (int) (0.04 * rate);
            ++k;
            nextBeatOut = map.outSampleForWarped (off + (double) k * beat);
        }

        if (clickLeft > 0)
        {
            const float v = (float) (std::sin (clickPhase) * clickEnv) * g;
            clickPhase += clickInc;
            clickEnv *= clickDecay;
            --clickLeft;
            for (int c = 0; c < numOut; ++c)
                if (outputs[c] != nullptr)
                    outputs[c][offset + i] += v;
        }
    }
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
