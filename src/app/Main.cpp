#include "MainComponent.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace gsp::ui
{

class GuitarStudioProApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "Guitar Studio Pro";
        options.folderName = "Guitar Studio Pro";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        settings = std::make_unique<juce::PropertiesFile> (options);

        mainWindow = std::make_unique<MainWindow> (getApplicationName(), *settings);
    }

    void shutdown() override
    {
        mainWindow = nullptr;
        settings = nullptr;
    }

    void systemRequestedQuit() override { quit(); }

private:
    // Holds the main screen. Down to its design size the layout simply stretches; in a
    // smaller window (small laptop screen, Windows display scaling) the whole screen is
    // scaled down to fit, so every control stays visible and usable.
    class FitToWindow final : public juce::Component
    {
    public:
        explicit FitToWindow (std::unique_ptr<juce::Component> c) : content (std::move (c))
        {
            preferredWidth = content->getWidth();
            preferredHeight = content->getHeight();
            addAndMakeVisible (*content);
            setSize (preferredWidth, preferredHeight);
        }

        void resized() override
        {
            const float scale = juce::jmin (1.0f, (float) getWidth() / (float) designWidth, (float) getHeight() / (float) designHeight);
            content->setTransform (juce::AffineTransform::scale (scale));
            content->setBounds (0, 0, juce::roundToInt ((float) getWidth() / scale), juce::roundToInt ((float) getHeight() / scale));
        }

        // smallest size the layout is made for; below it the screen is scaled down
        static constexpr int designWidth = 1320, designHeight = 880;
        int preferredWidth = designWidth, preferredHeight = designHeight;

    private:
        std::unique_ptr<juce::Component> content;
    };

    class MainWindow final : public juce::DocumentWindow
    {
    public:
        MainWindow (const juce::String& name, juce::PropertiesFile& settingsIn)
            : DocumentWindow (name, colours::background, DocumentWindow::allButtons), settings (settingsIn)
        {
            setUsingNativeTitleBar (true);
            auto* fit = new FitToWindow (std::make_unique<MainComponent> (settings));
            const int designW = fit->preferredWidth, designH = fit->preferredHeight;
            setContentOwned (fit, true);
            setResizable (true, true);
            setResizeLimits (800, 520, 8000, 6000);

            if (! restoreSavedPosition())
            {
                // first start: as big as the design, but never larger than the screen
                // (leaving room for the title bar and the taskbar)
                const auto area = screenArea();
                const int w = juce::jmin (designW, area.getWidth() - 40);
                const int h = juce::jmin (designH, area.getHeight() - 70);
                setBounds (area.getX() + (area.getWidth() - w) / 2, area.getY() + 40 + (area.getHeight() - 70 - h) / 2, w, h);
            }
            setVisible (true);
        }

        ~MainWindow() override { savePosition(); }

        void closeButtonPressed() override
        {
            savePosition();
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }

    private:
        static juce::Rectangle<int> screenArea()
        {
            if (const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                return d->userArea;
            return { 0, 0, 1280, 720 };
        }

        void savePosition()
        {
            settings.setValue ("windowState", getWindowStateAsString());
            settings.saveIfNeeded();
        }

        // the size and place the user left the window in, if it is still fully reachable
        // (the title bar on a connected screen)
        bool restoreSavedPosition()
        {
            const auto state = settings.getValue ("windowState");
            if (state.isEmpty() || ! restoreWindowStateFromString (state))
                return false;
            if (isFullScreen() || isMinimised())
                return true;
            const auto b = getBounds();
            for (const auto& d : juce::Desktop::getInstance().getDisplays().displays)
                if (d.userArea.contains (juce::Rectangle<int> (b.getX(), b.getY() - 30, b.getWidth(), b.getHeight() + 30)))
                    return true;
            return false;
        }

        juce::PropertiesFile& settings;
    };

    std::unique_ptr<juce::PropertiesFile> settings;
    std::unique_ptr<MainWindow> mainWindow;
};

} // namespace gsp::ui

START_JUCE_APPLICATION (gsp::ui::GuitarStudioProApplication)
