#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace re100r
{

enum class ExportFormat { wav24 = 1, wav32f, wav16, aiff24, flac24 };

const char* exportFormatName (ExportFormat);
juce::String exportFormatExtension (ExportFormat);
ExportFormat parseExportFormat (const juce::String&);   // "wav24", "wav32f", "wav16", "aiff", "flac"

/** Reads up to two channels of a file into memory. */
bool readAudioFile (juce::AudioFormatManager&, const juce::File&, juce::AudioBuffer<float>& out,
                    double& sampleRate, juce::String& error);

/** Writes atomically (temp file + rename). */
bool writeAudioFile (const juce::File&, const juce::AudioBuffer<float>&, double sampleRate, ExportFormat,
                     juce::String& error);

} // namespace re100r
