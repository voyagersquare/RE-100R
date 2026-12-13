#include "PluginProcessor.h"

#include "ui/Theme.h"

namespace re100r
{

//==============================================================================
/** One look-and-feel for every plugin instance in the process. */
struct PluginProcessor::ThemeHolder
{
    Theme theme;
    ThemeHolder()  { juce::LookAndFeel::setDefaultLookAndFeel (&theme); }
    ~ThemeHolder() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
};

//==============================================================================
class PluginEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PluginEditor (PluginProcessor& p) : juce::AudioProcessorEditor (p), proc (p)
    {
        auto size = proc.editorSize;      // read first: resized() below overwrites it
        addAndMakeVisible (proc.getUI());
        setResizable (true, true);
        setResizeLimits (1280, 600, 6000, 4000);
        if (size.x <= 0 || size.y <= 0)
            size = { 1460, 820 };
        setSize (size.x, size.y);
        setWantsKeyboardFocus (false);
    }

    ~PluginEditor() override
    {
        // the session component belongs to the processor and outlives the editor window
        removeChildComponent (&proc.getUI());
    }

    void paint (juce::Graphics& g) override  { g.fillAll (Colours::windowBg); }

    void resized() override
    {
        proc.getUI().setBounds (getLocalBounds());
        proc.editorSize = { getWidth(), getHeight() };
    }

private:
    PluginProcessor& proc;
};

//==============================================================================
PluginProcessor::PluginProcessor()
    : juce::AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    auto add = [this] (const char* id, const char* name, float lo, float hi, float step, const char* unit)
    {
        auto p = std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name,
                                                              juce::NormalisableRange<float> (lo, hi, step), 0.0f,
                                                              juce::AudioParameterFloatAttributes().withLabel (unit));
        auto* raw = p.get();
        addParameter (p.release());
        return raw;
    };
    bridge.pitch   = add ("pitch",   "Pitch",    -24.0f, 24.0f, 0.01f, "st");
    bridge.formant = add ("formant", "Formant",  -12.0f, 12.0f, 0.01f, "st");
    bridge.gain    = add ("gain",    "Out Gain", -24.0f, 12.0f, 0.1f,  "dB");

    ui = std::make_unique<MainComponent> (&bridge);
    engine = &ui->getEngine();
    ui->onStateChanged = [this] (const juce::String& json)
    {
        {
            const juce::ScopedLock sl (stateLock);
            cachedState = json;
        }
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    };
}

PluginProcessor::~PluginProcessor()
{
    *alive = false;
    ui = nullptr;
}

//==============================================================================
bool PluginProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void PluginProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine->prepare (sampleRate, samplesPerBlock);
}

void PluginProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    buffer.clear();

    const int n = buffer.getNumSamples();
    const int numOut = std::min (buffer.getNumChannels(), 8);
    if (n <= 0 || numOut <= 0)
        return;

    AudioEngine::HostSync hs;
    bool hostPlaying = false, looping = false;
    double loopStart = 0.0, loopEnd = 0.0, barPpq = 4.0;

    if (auto* ph = getPlayHead())
    {
        if (const auto pos = ph->getPosition())
        {
            if (const auto bpm = pos->getBpm(); bpm.hasValue() && *bpm > 0.0)
            {
                hs.bpm = *bpm;
                engine->setHostTempo (*bpm);
            }
            if (const auto ts = pos->getTimeSignature(); ts.hasValue() && ts->numerator > 0 && ts->denominator > 0)
                barPpq = ts->numerator * 4.0 / ts->denominator;
            if (const auto ppq = pos->getPpqPosition(); ppq.hasValue())
            {
                hs.ppq = *ppq;
                hostPlaying = pos->getIsPlaying();
            }
            if (pos->getIsLooping())
                if (const auto lp = pos->getLoopPoints(); lp.hasValue() && lp->ppqEnd > lp->ppqStart)
                {
                    looping = true;
                    loopStart = lp->ppqStart;
                    loopEnd = lp->ppqEnd;
                }
        }
    }

    const bool sync = hostPlaying && engine->isHostSyncEnabled();
    if (sync && ! hostWasPlaying)
        engine->pause();          // the DAW takes over from a preview in the plugin
    hostWasPlaying = sync;
    hs.startPpq = (engine->getHostStartBar() - 1) * barPpq;
    hs.barPpq = barPpq;
    hs.startOnPlay = engine->getHostStartOnPlay();

    float* ptrs[8] {};
    auto run = [&] (int offset, int len, const AudioEngine::HostSync* h)
    {
        if (len <= 0) return;
        for (int c = 0; c < numOut; ++c)
            ptrs[c] = buffer.getWritePointer (c, offset);
        engine->process (ptrs, numOut, len, h);
    };

    if (! sync)
    {
        run (0, n, nullptr);
        return;
    }

    // a DAW loop that wraps inside this block: render up to the loop end, then from the loop start
    const double ppqPerSample = hs.bpm / 60.0 / getSampleRate();
    int first = n;
    if (looping && hs.ppq < loopEnd && hs.ppq + n * ppqPerSample > loopEnd)
        first = juce::jlimit (0, n, (int) std::ceil ((loopEnd - hs.ppq) / ppqPerSample));
    run (0, first, &hs);
    if (first < n)
    {
        auto wrapped = hs;
        wrapped.ppq = loopStart + (hs.ppq + first * ppqPerSample - loopEnd);
        run (first, n - first, &wrapped);
    }
}

//==============================================================================
juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    return new PluginEditor (*this);
}

void PluginProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::String json;
    if (juce::MessageManager::existsAndIsCurrentThread() && ui != nullptr)
    {
        json = ui->getStateJson();
        const juce::ScopedLock sl (stateLock);
        cachedState = json;
    }
    else
    {
        const juce::ScopedLock sl (stateLock);
        json = cachedState;
    }

    juce::ValueTree t ("RE100R");
    t.setProperty ("session", json, nullptr);
    t.setProperty ("editorW", editorSize.x, nullptr);
    t.setProperty ("editorH", editorSize.y, nullptr);
    juce::MemoryOutputStream mos (dest, false);
    t.writeToStream (mos);
}

void PluginProcessor::setStateInformation (const void* data, int size)
{
    const auto t = juce::ValueTree::readFromData (data, (size_t) size);
    if (! t.isValid() || ! t.hasType ("RE100R"))
        return;

    const juce::String json = t.getProperty ("session").toString();
    editorSize = { (int) t.getProperty ("editorW", 0), (int) t.getProperty ("editorH", 0) };
    {
        const juce::ScopedLock sl (stateLock);
        cachedState = json;
    }

    if (juce::MessageManager::existsAndIsCurrentThread())
        ui->restoreStateJson (json);
    else
        juce::MessageManager::callAsync ([this, json, flag = alive]
        {
            if (*flag) ui->restoreStateJson (json);
        });
}

} // namespace re100r

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new re100r::PluginProcessor();
}
