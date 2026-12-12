#include "AudioFileIO.h"

namespace re100r
{

const char* exportFormatName (ExportFormat f)
{
    switch (f)
    {
        case ExportFormat::wav24:  return "WAV  24-bit";
        case ExportFormat::wav32f: return "WAV  32-bit float";
        case ExportFormat::wav16:  return "WAV  16-bit";
        case ExportFormat::aiff24: return "AIFF 24-bit";
        case ExportFormat::flac24: return "FLAC 24-bit";
    }
    return "";
}

juce::String exportFormatExtension (ExportFormat f)
{
    switch (f)
    {
        case ExportFormat::aiff24: return ".aif";
        case ExportFormat::flac24: return ".flac";
        case ExportFormat::wav24:
        case ExportFormat::wav32f:
        case ExportFormat::wav16:  break;
    }
    return ".wav";
}

ExportFormat parseExportFormat (const juce::String& s)
{
    const auto t = s.toLowerCase();
    if (t.contains ("32"))   return ExportFormat::wav32f;
    if (t.contains ("16"))   return ExportFormat::wav16;
    if (t.contains ("aif"))  return ExportFormat::aiff24;
    if (t.contains ("flac")) return ExportFormat::flac24;
    return ExportFormat::wav24;
}

bool readAudioFile (juce::AudioFormatManager& fm, const juce::File& file, juce::AudioBuffer<float>& out,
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
        error = "The file is empty or too long: " + file.getFileName();
        return false;
    }

    const int channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
    out.setSize (channels, (int) reader->lengthInSamples);
    reader->read (&out, 0, (int) reader->lengthInSamples, 0, true, channels > 1);
    sampleRate = reader->sampleRate;
    return true;
}

bool writeAudioFile (const juce::File& file, const juce::AudioBuffer<float>& buffer, double sampleRate,
                     ExportFormat fmt, juce::String& error)
{
    std::unique_ptr<juce::AudioFormat> format;
    int bits = 24;
    auto sampleFormat = juce::AudioFormatWriterOptions::SampleFormat::integral;
    switch (fmt)
    {
        case ExportFormat::wav32f: format = std::make_unique<juce::WavAudioFormat>(); bits = 32;
                                   sampleFormat = juce::AudioFormatWriterOptions::SampleFormat::floatingPoint; break;
        case ExportFormat::wav16:  format = std::make_unique<juce::WavAudioFormat>(); bits = 16; break;
        case ExportFormat::aiff24: format = std::make_unique<juce::AiffAudioFormat>(); break;
        case ExportFormat::flac24: format = std::make_unique<juce::FlacAudioFormat>(); break;
        case ExportFormat::wav24:  format = std::make_unique<juce::WavAudioFormat>(); break;
    }

    if (! file.getParentDirectory().createDirectory())
    {
        error = "Cannot create folder " + file.getParentDirectory().getFullPathName();
        return false;
    }

    juce::TemporaryFile temp (file);
    {
        std::unique_ptr<juce::OutputStream> os (temp.getFile().createOutputStream().release());
        if (os == nullptr) { error = "Cannot write to " + file.getFullPathName(); return false; }

        const auto opts = juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                              .withNumChannels (buffer.getNumChannels()).withBitsPerSample (bits)
                              .withSampleFormat (sampleFormat);
        auto writer = format->createWriterFor (os, opts);
        if (writer == nullptr) { error = "This format does not support these settings."; return false; }
        if (! writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()))
        {
            error = "Writing failed (disk full?).";
            return false;
        }
    }

    if (! temp.overwriteTargetFileWithTemporary())
    {
        error = "Cannot replace " + file.getFullPathName();
        return false;
    }
    return true;
}

} // namespace re100r
