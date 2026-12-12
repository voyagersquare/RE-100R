#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace re100r
{

struct MusicalKey
{
    int   tonic = -1;        // 0 = C ... 11 = B, -1 = unknown
    bool  minor = false;
    float confidence = 0.0f; // 0..1 (difference between best and second-best match)

    bool isValid() const noexcept { return tonic >= 0 && tonic < 12; }
    bool operator== (const MusicalKey& o) const noexcept { return tonic == o.tonic && minor == o.minor; }
};

/** Chromagram + Krumhansl-Kessler key profiles over the whole file. */
MusicalKey detectKey (const juce::AudioBuffer<float>& buffer, double sampleRate);

/** "A min", "C maj" ... */
juce::String keyName (const MusicalKey&, bool shortForm = false);
/** Parses "Am", "A min", "C#", "Ebm", "F# major"... */
MusicalKey parseKey (const juce::String&);

/** Semitone shift (-6..+5) that turns 'from' into 'to'. If the modes differ the relative key of the
    target is used (A min -> C maj = 0, A min -> D maj = +5 via B min), as pitch shifting cannot change mode. */
int keyShiftSemitones (const MusicalKey& from, const MusicalKey& to);

/** Key after shifting by a whole number of semitones. */
MusicalKey transposeKey (const MusicalKey&, int semitones);

} // namespace re100r
