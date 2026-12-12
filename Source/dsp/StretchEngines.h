#pragma once

#include "WarpMap.h"

#include <memory>
#include <vector>
#include <cstdint>

namespace re100r
{

/** Read-only view of the source audio. Reads outside [0, length) return silence. */
struct SourceAudio
{
    const float* const* channels = nullptr;
    int     numChannels = 0;
    int64_t length      = 0;

    inline float sample (int c, int64_t i) const noexcept
    {
        return (i >= 0 && i < length) ? channels[c][i] : 0.0f;
    }

    /** Copies n samples starting at 'start' (may be negative / past the end) into dest. */
    void copy (int channel, int64_t start, float* dest, int n) const noexcept;
};

enum class EngineType
{
    rubberBandR3 = 0,    // Rubber Band R3 "Finer" - highest quality
    rubberBandR3Short,   // R3 with short window - tighter transients (drums, percussive)
    rubberBandR2,        // Rubber Band R2 "Faster" - classic, low CPU
    signalsmith,         // Signalsmith Stretch - modern spectral, very low CPU
    numEngines
};

const char* engineName (EngineType);
const char* engineShortName (EngineType);

struct StretchParams
{
    float pitchSemitones   = 0.0f;
    float formantSemitones = 0.0f;
    bool  preserveFormants = false;

    bool operator== (const StretchParams& o) const noexcept
    {
        return pitchSemitones == o.pitchSemitones && formantSemitones == o.formantSemitones
            && preserveFormants == o.preserveFormants;
    }
    bool operator!= (const StretchParams& o) const noexcept { return ! operator== (o); }
};

/** Streaming time-stretch engine driven by an output->source time map.
    render() produces output for output samples [outPos, outPos + n) and pulls whatever
    source audio it needs, so warping (variable ratio) is sample-accurate on the timeline. */
class StretchEngine
{
public:
    virtual ~StretchEngine() = default;

    /** realtime = true favours even CPU load (live playback). */
    virtual void prepare (int numChannels, double sampleRate, int maxBlockSize, bool realtime) = 0;
    virtual void setParams (const StretchParams&) = 0;

    /** Resets and primes the engine so that the next render() starts exactly at outPos. */
    virtual void start (const SourceAudio&, const TimeMap&, int64_t outPos) = 0;
    virtual void render (const SourceAudio&, const TimeMap&, int64_t outPos, float* const* out, int numSamples) = 0;

    /** Position of the next source sample that will be read (for input metering). */
    virtual int64_t getInputCursor() const noexcept = 0;

    virtual EngineType type() const noexcept = 0;

    static std::unique_ptr<StretchEngine> create (EngineType);
};

} // namespace re100r
