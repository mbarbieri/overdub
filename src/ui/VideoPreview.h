#pragma once

#include "ui/CameraStage.h"
#include "ui/VideoScreen.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>

// Edit mode's Video Preview (GLOSSARY.md): the small picture docked at the Mixer region's right end
// while the camera is Armed. Like Record mode's stage it shows the camera (CameraStage) or Video
// Take playback (VideoScreen); which one is the caller's choice (stageShowsLiveFeed). While the
// Practice Speed is not 100% it shows neither: video is paused, with a note (ADR 0009).
//
// Message thread only.
namespace overdub::ui
{
// "Video paused at 80% Practice Speed".
std::string videoPausedText (int practiceSpeedPercent);

class VideoPreview final : public juce::Component
{
public:
    VideoPreview();

    // previewLayer: the camera's feed (a CALayer*, OpenSong::cameraPreviewLayer), or null for
    // `message`. playback: show `playback` instead of `camera`. Paused at any practiceSpeedPercent
    // but 100.
    void show (void* previewLayer, const juce::String& message, bool playback, int practiceSpeedPercent);
    bool showsPlayback() const { return playback.isVisible(); }
    bool isPaused() const { return note.isNotEmpty(); }
    // videoPausedText while paused, empty otherwise.
    const juce::String& pausedNote() const { return note; }

    void resized() override;
    void paint (juce::Graphics& g) override;

    CameraStage camera;
    VideoScreen playback;

private:
    juce::String note;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VideoPreview)
};
} // namespace overdub::ui
