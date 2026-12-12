#include "Batch.h"

namespace re100r
{

BatchResult processBatchFile (const juce::File& input, const BatchSettings& s, juce::AudioFormatManager& fm,
                              const std::function<bool (double)>& progress)
{
    BatchResult r;
    juce::AudioBuffer<float> audio;
    double sr = 0.0;
    if (! readAudioFile (fm, input, audio, sr, r.error))
        return r;

    if (progress && ! progress (0.05)) { r.error = "Cancelled"; return r; }

    const auto analysis = analyseAudio (audio, sr);
    r.detectedBpm = analysis.bpm;
    r.detectedKey = analysis.key;

    // ---- tempo
    if (s.matchTempo && s.targetBpm > 0.0)
    {
        if (analysis.bpm <= 0.0)
        {
            r.error = "Tempo could not be detected";
            return r;
        }
        double src = analysis.bpm;
        if (s.smartTempo)
        {
            // pick the octave of the detected tempo closest to the target (e.g. 64 -> 128)
            while (src * 1.5 < s.targetBpm) src *= 2.0;
            while (src > s.targetBpm * 1.5) src *= 0.5;
        }
        r.speed = s.targetBpm / src;
    }

    // ---- key
    r.pitch = s.extraPitch;
    if (s.targetKey.isValid())
    {
        if (! analysis.key.isValid())
        {
            r.error = "Key could not be detected";
            return r;
        }
        r.pitch += keyShiftSemitones (analysis.key, s.targetKey);
    }

    if (progress && ! progress (0.15)) { r.error = "Cancelled"; return r; }

    RenderSettings rs;
    rs.engine = s.engine;
    rs.speed = r.speed;
    rs.params.pitchSemitones = (float) r.pitch;
    rs.params.preserveFormants = s.preserveFormants;
    rs.normalise = s.normalise;

    juce::AudioBuffer<float> out;
    const bool ok = renderOffline (audio, sr, rs, out, [&] (double p) { return ! progress || progress (0.15 + 0.8 * p); });
    if (! ok)
    {
        r.error = "Cancelled";
        return r;
    }

    // ---- output name
    juce::String suffix = s.suffix;
    if (suffix.isEmpty())
    {
        if (s.matchTempo) suffix << "_" << juce::String (s.targetBpm, s.targetBpm == std::floor (s.targetBpm) ? 0 : 2) << "bpm";
        if (s.targetKey.isValid()) suffix << "_" << keyName (s.targetKey, true).replace ("#", "s");
        else if (s.extraPitch != 0.0) suffix << "_" << (s.extraPitch > 0 ? "+" : "") << juce::String (s.extraPitch, 1) << "st";
        if (suffix.isEmpty()) suffix = "_re100r";
    }
    const auto folder = s.outputFolder == juce::File() ? input.getParentDirectory() : s.outputFolder;
    r.output = folder.getChildFile (input.getFileNameWithoutExtension() + suffix + exportFormatExtension (s.format));
    if (r.output == input)
    {
        r.error = "Output would overwrite the input file";
        return r;
    }

    if (! writeAudioFile (r.output, out, sr, s.format, r.error))
        return r;

    if (progress) progress (1.0);
    r.ok = true;
    return r;
}

} // namespace re100r
