#include "StretchEngines.h"

#include <rubberband/RubberBandStretcher.h>
#include <signalsmith-stretch/signalsmith-stretch.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace re100r
{

void SourceAudio::copy (int channel, int64_t start, float* dest, int n) const noexcept
{
    int64_t i = start;
    int pos = 0;

    // leading silence
    while (pos < n && i < 0) { dest[pos++] = 0.0f; ++i; }

    if (pos < n && i < length)
    {
        const int count = (int) std::min<int64_t> (n - pos, length - i);
        std::memcpy (dest + pos, channels[channel] + i, sizeof (float) * (size_t) count);
        pos += count;
    }

    while (pos < n) dest[pos++] = 0.0f;
}

const char* engineName (EngineType t)
{
    switch (t)
    {
        case EngineType::rubberBandR3:      return "Pro  \xc2\xb7  R3";
        case EngineType::rubberBandR3Short: return "Transient  \xc2\xb7  R3";
        case EngineType::rubberBandR2:      return "Classic  \xc2\xb7  R2";
        case EngineType::signalsmith:       return "Fast  \xc2\xb7  Signalsmith";
        default: break;
    }
    return "";
}

const char* engineShortName (EngineType t)
{
    switch (t)
    {
        case EngineType::rubberBandR3:      return "Pro";
        case EngineType::rubberBandR3Short: return "Transient";
        case EngineType::rubberBandR2:      return "Classic";
        case EngineType::signalsmith:       return "Fast";
        default: break;
    }
    return "";
}

namespace
{
    constexpr double minRatio = 1.0 / 16.0;
    constexpr double maxRatio = 16.0;

    //==========================================================================
    /** Lets Signalsmith read straight from the source with bounds checking. */
    struct SourceReader
    {
        const SourceAudio* src;
        int64_t offset;

        struct Channel
        {
            const SourceAudio* src;
            int channel;
            int64_t offset;
            float operator[] (int i) const noexcept { return src->sample (channel, offset + i); }
        };

        Channel operator[] (int c) const noexcept { return { src, c, offset }; }
    };

    //==========================================================================
    class SignalsmithEngine final : public StretchEngine
    {
    public:
        void prepare (int ch, double sr, int, bool realtime) override
        {
            channels = ch;
            sampleRate = sr;
            stretch.presetDefault (ch, (float) sr, realtime);
            applyParams();
        }

        void setParams (const StretchParams& p) override
        {
            if (p != params)
            {
                params = p;
                applyParams();
            }
        }

        void start (const SourceAudio& src, const TimeMap& map, int64_t outPos) override
        {
            const int iL = stretch.inputLatency();
            const int oL = stretch.outputLatency();

            const int64_t s0 = (int64_t) std::llround (map.srcSampleAt ((double) outPos));
            const int64_t sAhead = (int64_t) std::llround (map.srcSampleAt ((double) (outPos + oL)));
            const int length = (int) std::max<int64_t> (iL, sAhead - s0 + iL);

            stretch.outputSeek (SourceReader { &src, s0 }, length);
            inputCursor = s0 + length;
        }

        void render (const SourceAudio& src, const TimeMap& map, int64_t outPos, float* const* out, int n) override
        {
            const int iL = stretch.inputLatency();
            const int oL = stretch.outputLatency();

            // processing time is oL samples ahead of the output; input is fed iL samples ahead of that
            const int64_t inputEnd = (int64_t) std::llround (map.srcSampleAt ((double) (outPos + n + oL))) + iL;
            const int count = (int) std::max<int64_t> (0, inputEnd - inputCursor);

            stretch.process (SourceReader { &src, inputCursor }, count, out, n);
            inputCursor += count;
        }

        int64_t getInputCursor() const noexcept override { return inputCursor - stretch.inputLatency(); }
        EngineType type() const noexcept override        { return EngineType::signalsmith; }

    private:
        void applyParams()
        {
            stretch.setTransposeSemitones (params.pitchSemitones);
            stretch.setFormantSemitones (params.formantSemitones, params.preserveFormants);
        }

        signalsmith::stretch::SignalsmithStretch<float> stretch;
        StretchParams params;
        int channels = 2;
        double sampleRate = 44100.0;
        int64_t inputCursor = 0;
    };

    //==========================================================================
    class RubberBandEngine final : public StretchEngine
    {
    public:
        using RB = RubberBand::RubberBandStretcher;

        explicit RubberBandEngine (EngineType t) : engineType (t) {}

        void prepare (int ch, double sr, int maxBlock, bool) override
        {
            channels = ch;
            sampleRate = sr;

            RB::Options opts = RB::OptionProcessRealTime | RB::OptionPitchHighConsistency | RB::OptionChannelsTogether;
            switch (engineType)
            {
                case EngineType::rubberBandR3:      opts |= RB::OptionEngineFiner; break;
                case EngineType::rubberBandR3Short: opts |= RB::OptionEngineFiner | RB::OptionWindowShort; break;
                default:                            opts |= RB::OptionEngineFaster | RB::OptionTransientsCrisp
                                                          | RB::OptionDetectorCompound | RB::OptionPhaseLaminar; break;
            }
            if (params.preserveFormants)
                opts |= RB::OptionFormantPreserved;

            options = opts;
            rb = std::make_unique<RB> ((size_t) sr, (size_t) ch, opts, 1.0, 1.0);
            rb->setMaxProcessSize ((size_t) chunkSize);

            const size_t bufSize = (size_t) std::max (chunkSize, maxBlock) + 16;
            inBuf.assign ((size_t) ch, std::vector<float> (bufSize, 0.0f));
            scratch.assign ((size_t) ch, std::vector<float> (bufSize, 0.0f));
            inPtrs.resize ((size_t) ch);
            scratchPtrs.resize ((size_t) ch);
            for (int c = 0; c < ch; ++c)
            {
                inPtrs[(size_t) c] = inBuf[(size_t) c].data();
                scratchPtrs[(size_t) c] = scratch[(size_t) c].data();
            }
            applyParams();
        }

        void setParams (const StretchParams& p) override
        {
            if (p == params)
                return;

            const bool formantModeChanged = p.preserveFormants != params.preserveFormants;
            params = p;

            if (rb != nullptr)
            {
                if (formantModeChanged)
                    rb->setFormantOption (p.preserveFormants ? RB::OptionFormantPreserved : RB::OptionFormantShifted);
                applyParams();
            }
        }

        void start (const SourceAudio& src, const TimeMap& map, int64_t outPos) override
        {
            rb->reset();
            applyParams();

            const int64_t s0 = (int64_t) std::llround (map.srcSampleAt ((double) outPos));
            rb->setTimeRatio (ratioFor (map, (double) s0));

            const int pad = (int) rb->getPreferredStartPad();
            pendingDiscard = (int) rb->getStartDelay();

            // feed real audio (instead of silence) as the start pad, so a seek has no fade-in
            int64_t pos = s0 - pad;
            while (pos < s0)
            {
                const int n = (int) std::min<int64_t> (chunkSize, s0 - pos);
                for (int c = 0; c < channels; ++c)
                    src.copy (c, pos, inPtrs[(size_t) c], n);
                rb->process (inPtrs.data(), (size_t) n, false);
                pos += n;
            }

            inputCursor = s0;
            lookahead = pad;
            referenceError = 0.0;
            smoothedError = 0.0;
            correction = 1.0;
            haveReference = false;
            blocksSinceStart = 0;
        }

        void render (const SourceAudio& src, const TimeMap& map, int64_t outPos, float* const* out, int n) override
        {
            int guard = 0;
            while (rb->available() < n + pendingDiscard && guard++ < 256)
            {
                // ratio for the audio that is about to be analysed (processing centre lags the input cursor)
                double ratio = ratioFor (map, (double) (inputCursor - lookahead));
                ratio *= correction;
                rb->setTimeRatio (std::clamp (ratio, minRatio, maxRatio));

                size_t req = rb->getSamplesRequired();
                if (req == 0) req = 256;
                const int count = (int) std::min<size_t> (req, (size_t) chunkSize);

                for (int c = 0; c < channels; ++c)
                    src.copy (c, inputCursor, inPtrs[(size_t) c], count);
                rb->process (inPtrs.data(), (size_t) count, false);
                inputCursor += count;
            }

            while (pendingDiscard > 0 && rb->available() > 0)
            {
                const int d = (int) std::min<int> (pendingDiscard, std::min (chunkSize, rb->available()));
                rb->retrieve (scratchPtrs.data(), (size_t) d);
                pendingDiscard -= d;
            }

            const int got = (int) rb->retrieve (out, (size_t) std::min (n, std::max (0, rb->available())));
            for (int c = 0; c < channels; ++c)
                std::fill (out[c] + got, out[c] + n, 0.0f);

            updateDriftCorrection (map, outPos + n);
        }

        int64_t getInputCursor() const noexcept override { return inputCursor - lookahead; }
        EngineType type() const noexcept override        { return engineType; }

        /** Exposed for the CLI drift test. */
        double lastError = 0.0;

    private:
        double ratioFor (const TimeMap& map, double srcSample) const noexcept
        {
            const double rate = map.rateAtSource (std::max (0.0, srcSample));
            return rate > 1.0e-9 ? 1.0 / rate : maxRatio;
        }

        /** Keeps the realtime stretcher locked to the warp map.
            err = how far the consumed input runs ahead of the produced output (in source samples).
            It is constant if the stretcher follows the map exactly; any drift nudges the ratio. */
        void updateDriftCorrection (const TimeMap& map, int64_t nextOutPos)
        {
            const double producedUpTo = map.srcSampleAt ((double) (nextOutPos + rb->available()));
            const double err = (double) inputCursor - producedUpTo;

            ++blocksSinceStart;
            if (! haveReference)
            {
                // average the internal lookahead over the first few blocks after a (re)start
                referenceError += err;
                if (blocksSinceStart >= referenceBlocks)
                {
                    referenceError /= (double) referenceBlocks;
                    haveReference = true;
                }
                correction = 1.0;
                return;
            }

            smoothedError += 0.05 * ((err - referenceError) - smoothedError);
            lastError = smoothedError;

            // consumed too much input -> stretch more (ratio up), and vice versa. Max +-4 %.
            const double rate = std::max (1.0e-3, map.rateAt ((double) nextOutPos));
            const double seconds = smoothedError / (rate * sampleRate);
            correction = std::clamp (1.0 + seconds * 0.5, 0.95, 1.05);
        }

        void applyParams()
        {
            if (rb == nullptr) return;
            const double pitch = std::pow (2.0, params.pitchSemitones / 12.0);
            rb->setPitchScale (pitch);

            if (engineType != EngineType::rubberBandR2)
            {
                const double f = std::pow (2.0, params.formantSemitones / 12.0);
                if (params.preserveFormants)
                    rb->setFormantScale (params.formantSemitones == 0.0f ? 0.0 : f);
                else
                    rb->setFormantScale (params.formantSemitones == 0.0f ? 0.0 : f * pitch);
            }
        }

        static constexpr int chunkSize = 4096;
        static constexpr int referenceBlocks = 24;

        EngineType engineType;
        std::unique_ptr<RB> rb;
        RB::Options options {};
        StretchParams params;
        int channels = 2;
        double sampleRate = 44100.0;
        std::vector<std::vector<float>> inBuf, scratch;
        std::vector<float*> inPtrs, scratchPtrs;
        int64_t inputCursor = 0;
        int lookahead = 0;
        int pendingDiscard = 0;
        double correction = 1.0, referenceError = 0.0, smoothedError = 0.0;
        bool haveReference = false;
        int blocksSinceStart = 0;
    };
}

std::unique_ptr<StretchEngine> StretchEngine::create (EngineType t)
{
    if (t == EngineType::signalsmith)
        return std::make_unique<SignalsmithEngine>();
    return std::make_unique<RubberBandEngine> (t);
}

} // namespace re100r
