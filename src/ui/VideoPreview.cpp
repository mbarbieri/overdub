#include "ui/VideoPreview.h"

#include "song/PracticeSpeed.h"
#include "ui/Colours.h"

namespace overdub::ui
{
std::string videoPausedText (int practiceSpeedPercent)
{
    return "Video paused at " + std::to_string (practiceSpeedPercent) + "% Practice Speed";
}

VideoPreview::VideoPreview()
    : camera (11.0f)
{
    addAndMakeVisible (camera);
    addChildComponent (playback);
}

void VideoPreview::show (void* previewLayer, const juce::String& message, bool showPlayback, int practiceSpeedPercent)
{
    const auto paused = practiceSpeedPercent != song::normalPracticeSpeed;
    camera.show (previewLayer, message);
    camera.setVisible (! paused && ! showPlayback);
    playback.setVisible (! paused && showPlayback);
    const auto shownNote = paused ? juce::String (videoPausedText (practiceSpeedPercent)) : juce::String();
    if (shownNote != note)
    {
        note = shownNote;
        repaint();
    }
}

void VideoPreview::resized()
{
    camera.setBounds (getLocalBounds());
    playback.setBounds (getLocalBounds().reduced (1));
}

void VideoPreview::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    if (! isPaused())
        return;
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (11.0f));
    g.drawFittedText (note, getLocalBounds().reduced (8), juce::Justification::centred, 2);
}
} // namespace overdub::ui
