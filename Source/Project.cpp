#include "Project.h"

namespace re100r
{

juce::String ProjectState::toJson (const juce::File& projectFile) const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("app", "RE-100R");
    root->setProperty ("version", formatVersion);
    root->setProperty ("audioFile", audioFile.getFullPathName());
    root->setProperty ("audioFileRelative", audioFile.getRelativePathFrom (projectFile.getParentDirectory()).replaceCharacter ('\\', '/'));
    root->setProperty ("engine", (int) engine);
    root->setProperty ("tempoPercent", tempoPercent);
    root->setProperty ("sourceBpm", sourceBpm);
    root->setProperty ("gridOffset", gridOffset);
    root->setProperty ("pitch", pitch);
    root->setProperty ("formant", formant);
    root->setProperty ("keepFormants", keepFormants);
    root->setProperty ("gainDb", gainDb);
    root->setProperty ("snap", snap);
    root->setProperty ("sourceKey", sourceKey);

    juce::Array<juce::var> mk;
    for (const auto& m : markers)
        mk.add (juce::Array<juce::var> { m.src, m.warped });
    root->setProperty ("markers", mk);

    auto* loop = new juce::DynamicObject();
    loop->setProperty ("on", loopOn);
    loop->setProperty ("start", loopStart);
    loop->setProperty ("end", loopEnd);
    root->setProperty ("loop", juce::var (loop));

    auto* ed = new juce::DynamicObject();
    ed->setProperty ("trimStart", edit.trimStart);
    ed->setProperty ("trimEnd", edit.trimEnd);
    ed->setProperty ("fadeIn", edit.fadeIn);
    ed->setProperty ("fadeOut", edit.fadeOut);
    ed->setProperty ("reversed", reversed);
    root->setProperty ("edit", juce::var (ed));

    auto* click = new juce::DynamicObject();
    click->setProperty ("on", clickOn);
    click->setProperty ("volumeDb", clickVolumeDb);
    root->setProperty ("metronome", juce::var (click));

    auto* plug = new juce::DynamicObject();
    plug->setProperty ("hostSync", hostSync);
    plug->setProperty ("startBar", startBar);
    plug->setProperty ("startOnPlay", startOnPlay);
    root->setProperty ("plugin", juce::var (plug));

    return juce::JSON::toString (juce::var (root));
}

juce::String ProjectState::fromJson (const juce::String& json, const juce::File& projectFile)
{
    juce::var v;
    const auto res = juce::JSON::parse (json, v);
    if (res.failed() || ! v.isObject())
        return "Not a valid RE-100R project file.";
    if ((int) v.getProperty ("version", 0) > formatVersion)
        return "This project was saved by a newer version of RE-100R.";

    auto num = [] (const juce::var& o, const char* key, double def) { const auto x = o.getProperty (key, def); return (double) x; };

    const juce::File abs (v.getProperty ("audioFile", "").toString());
    const auto rel = projectFile.getParentDirectory().getChildFile (v.getProperty ("audioFileRelative", "").toString());
    audioFile = abs.existsAsFile() ? abs : (rel.existsAsFile() ? rel : abs);

    engine = (EngineType) juce::jlimit (0, (int) EngineType::numEngines - 1, (int) v.getProperty ("engine", 0));
    tempoPercent = juce::jlimit (25.0, 400.0, num (v, "tempoPercent", 100.0));
    sourceBpm = juce::jlimit (20.0, 400.0, num (v, "sourceBpm", 120.0));
    gridOffset = num (v, "gridOffset", 0.0);
    pitch = juce::jlimit (-24.0, 24.0, num (v, "pitch", 0.0));
    formant = juce::jlimit (-12.0, 12.0, num (v, "formant", 0.0));
    keepFormants = (bool) v.getProperty ("keepFormants", false);
    gainDb = juce::jlimit (-24.0, 12.0, num (v, "gainDb", 0.0));
    snap = (bool) v.getProperty ("snap", true);
    sourceKey = v.getProperty ("sourceKey", "").toString();

    markers.clear();
    if (auto* arr = v.getProperty ("markers", juce::var()).getArray())
        for (const auto& m : *arr)
            if (m.isArray() && m.size() >= 2)
                markers.push_back ({ (double) m[0], (double) m[1] });

    const auto loop = v.getProperty ("loop", juce::var());
    loopOn = (bool) loop.getProperty ("on", false);
    loopStart = num (loop, "start", 0.0);
    loopEnd = num (loop, "end", 0.0);

    const auto ed = v.getProperty ("edit", juce::var());
    edit.trimStart = juce::jmax (0.0, num (ed, "trimStart", 0.0));
    edit.trimEnd = num (ed, "trimEnd", -1.0);
    edit.fadeIn = juce::jmax (0.0, num (ed, "fadeIn", 0.0));
    edit.fadeOut = juce::jmax (0.0, num (ed, "fadeOut", 0.0));
    reversed = (bool) ed.getProperty ("reversed", false);

    const auto click = v.getProperty ("metronome", juce::var());
    clickOn = (bool) click.getProperty ("on", false);
    clickVolumeDb = juce::jlimit (-48.0, 0.0, num (click, "volumeDb", -12.0));

    const auto plug = v.getProperty ("plugin", juce::var());
    hostSync = (bool) plug.getProperty ("hostSync", true);
    startBar = juce::jlimit (1, 9999, (int) plug.getProperty ("startBar", 1));
    startOnPlay = (bool) plug.getProperty ("startOnPlay", true);
    return {};
}

} // namespace re100r
