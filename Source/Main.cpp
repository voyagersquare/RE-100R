#include <juce_gui_extra/juce_gui_extra.h>

#include "MainComponent.h"
#include "ui/Theme.h"

namespace re100r
{

class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (const juce::String& name)
        : DocumentWindow (name, Colours::windowBg, DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (content = new MainComponent(), true);
        content->onTitleChanged = [this] (const juce::String& t) { setName (t); };
        setResizable (true, true);
        setResizeLimits (1460, 640, 10000, 10000);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

    MainComponent* content = nullptr;
};

class Application final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return true; }

    void initialise (const juce::String& commandLine) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&theme);
        window = std::make_unique<MainWindow> (getApplicationName());

        const auto arg = commandLine.unquoted().trim();
        if (arg.isNotEmpty() && juce::File::isAbsolutePath (arg) && juce::File (arg).existsAsFile())
            window->content->openFile (juce::File (arg));
    }

    void shutdown() override
    {
        window = nullptr;
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override
    {
        if (window != nullptr) window->content->requestQuit();
        else quit();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        const auto arg = commandLine.unquoted().trim();
        if (window != nullptr && juce::File::isAbsolutePath (arg) && juce::File (arg).existsAsFile())
            window->content->openFile (juce::File (arg));
    }

private:
    Theme theme;
    std::unique_ptr<MainWindow> window;
};

} // namespace re100r

START_JUCE_APPLICATION (re100r::Application)
