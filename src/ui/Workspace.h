#pragma once

#include "capture/Camera.h"
#include "capture/CameraCalibration.h"
#include "capture/LoopbackRun.h"
#include "plugin/AudioUnitLoader.h"
#include "song/SongPackage.h"
#include "ui/CalibrationPanel.h"
#include "ui/DeviceSettingsPanel.h"
#include "ui/LiveAudio.h"
#include "ui/MainComponent.h"
#include "ui/OpenSong.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the main window does with the live audio and the open Song, apart from its menus, dialogs
// and settings window: it owns the LiveAudio, the open Song (a ui::OpenSong), a running loopback
// calibration, the calibration results and a device change not answered yet.
//
// It owns the App group of Intents (ADR 0008): run (AppIntent), which the MainComponent's run
// hands every one of them. The window keeps only what needs a native dialog or window, and the two
// things that cannot live in src/ui: showing the Settings window (onShowSettings) and quitting the
// app (onQuit).
//
// Invariants:
// - Opening another Song, changing the device, closing and quitting each finish a running Pass
//   first (ui::OpenSong's invariant).
// - Device changes (ADR 0004 amendment): the audio opens at the open Song's rate when the device
//   offers it; otherwise the Song opens without audio. A device lost or reconfigured is answered at
//   once; a saved choice that came back or a device that appeared waits until
//   nothingRunsButAnExport().
// - The Last Song is recorded at the first tick() after showSong has shown it, so one whose open
//   fails or never finishes (a crash, in the open or its first callbacks) is never recorded.
// - A loopback calibration detaches the open Song from the engine; the Song is bound again only
//   once the audio thread has taken the newest plan, so no plan renders the Song's plugins while
//   they are prepared again (OpenSong::attachAudio's invariant). The LiveAudio is the latency
//   offset's one owner, from which the open Song takes it for its next Pass.
//
// Message thread only. The MainComponent, the camera and whatever the Instantiator uses must
// outlive the Workspace; the settings panels must outlive their attachment.
namespace overdub::ui
{
// The per-machine files the Workspace reads and writes (the app's defaults, a temp folder in tests).
struct WorkspaceFiles
{
    juce::File deviceSettings;
    juce::File latencyCalibration;
    juce::File cameraCalibration;
    // Separation: the installed model and the overdub-separate helper. Empty: a Separation is
    // unavailable.
    juce::File separationModel = {};
    juce::File separationHelper = {};
    // The Last Song (ui/LastSong.h). Empty: neither read nor recorded.
    juce::File lastSong = {};

    static WorkspaceFiles defaults();
};

class Workspace
{
public:
    // Takes the audio opened at launch (no Song is open yet). `openAudio` opens it again on every
    // device change.
    Workspace (MainComponent& content,
               std::unique_ptr<LiveAudio> audio,
               OpenLiveAudio openAudio,
               capture::Camera* camera,
               plugin::Instantiator instantiate,
               WorkspaceFiles files);
    // Stops a loopback run and closes the Song (finishing a running Pass while the device runs),
    // without calling onOpenSongChanged.
    ~Workspace();

    Workspace (const Workspace&) = delete;
    Workspace& operator= (const Workspace&) = delete;

    // Null while no Song is open.
    OpenSong* openSong() const { return song.get(); }
    LiveAudio& liveAudio() const { return *live; }
    // True when no Pass, Separation, conversion or loopback run is running; an export may be. A
    // device change that may wait is answered only then.
    bool nothingRunsButAnExport() const;

    // Runs one App Intent. An Error is presented by its tier, except ui.no_song_open, which is logged
    // at debug.
    IntentResult run (const AppIntent& intent);

    // Closes the open Song (finishing a running Pass) and shows this one. The package's open Notices
    // are shown.
    void showSong (std::unique_ptr<song::SongPackage> package, const std::vector<song::Notice>& notices);
    void closeSong();

    // The settings window's panels (null to detach): their gestures run App Intents, and they show
    // the device choices and the CalibrationState at once and on every change.
    void attachSettingsPanels (DeviceSettingsPanel* devices, CalibrationPanel* calibration);
    const CalibrationState& calibration() const { return calibrationState; }

    // What runs now: the open Song's activity, else a loopback run (calibration_latency), else idle.
    ActivityKind activityKind() const;
    // Every activity started and finished in this Workspace, the open Songs' included.
    const ActivityLog& activities() const { return activityLog; }

    // Call regularly (window timer): records the Last Song, answers a device change the LiveAudio
    // reported once it may, and advances a loopback run (`now` is its clock).
    void tick (song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());

    // Called after the open Song changed (opened, closed): the window's title follows it.
    std::function<void()> onOpenSongChanged;
    // show_settings: shows (true) or hides the Settings window, which attaches its panels.
    std::function<void (bool shown)> onShowSettings;
    // quit, once allowed: quits the app.
    std::function<void()> onQuit;

private:
    IntentResult newSongAt (const juce::File& chosen);
    // A package is never open twice: the chosen location is the open Song's.
    bool isOpenSong (const juce::File& chosen) const;
    // The open Song again changes nothing.
    IntentResult openSongFrom (const juce::File& chosen);
    // ui.no_last_song (quiet) when none is recorded, also for an unreadable file. A package that is not
    // there, or that fails to open, is a Notice; only the second forgets it.
    IntentResult reopenLastSong();
    IntentResult duplicateSongTo (const juce::File& chosen);
    IntentResult convertSampleRate (int toRate);
    IntentResult showSettings (bool shown);
    // Saves this device choice and opens the audio again with it.
    IntentResult applyDeviceSettings (const engine::DeviceSettings& settings);
    IntentResult measureLatency();
    IntentResult saveLatencyCalibration (song::SampleCount offsetSamples);
    IntentResult measureClapPass();
    // key.outputDevice is the clap Pass's (its Video Take's), not necessarily the one open now.
    IntentResult saveCameraCalibration (const capture::CameraCalibrationKey& key, double offsetMs);
    IntentResult quit();
    // Records the open Song as the Last Song once after it was shown, unless files.lastSong is empty.
    void recordLastSong();
    // A result handled here: presented by its tier, then returned.
    IntentResult presented (core::Error error);

    // Closes the live audio and opens it again (at the open Song's rate when offered), binds the
    // open Song and shows what the user needs to know.
    void reopenAudio();
    // Replaces the live audio with one opened for `songRate`; the latency result goes with the old one.
    void swapAudio (std::optional<int> songRate);
    void watchDevices();
    void answerSongRateChange();
    // ui.device_rate_substituted (a Notice) when a picked rate opened at another one.
    void showRateSubstitution (int requestedRate);
    void answerDeviceChange();
    void pollLatencyRun (song::SongPackage::Clock::time_point now);
    bool latencyMeasuring() const;
    // Finishes a running Pass and unbinds the engine; errors go to the content.
    void detachAudio();
    void showRateMismatch();
    void showLatencyNoticeIfUncalibrated();
    CalibrationStatus calibrationStatus() const;
    // Shows the current device choices and calibrations in the attached panels.
    void refreshSettingsPanels();
    // Reads the stored calibrations again and shows the CalibrationState in the attached panel.
    void refreshCalibration();
    std::optional<int> openSongRate() const;

    MainComponent& content;
    OpenLiveAudio openAudio;
    capture::Camera* camera;
    plugin::Instantiator instantiate;
    WorkspaceFiles files;
    DeviceSettingsPanel* devicePanel = nullptr;
    CalibrationPanel* calibrationPanel = nullptr;
    // The device change reported and not answered yet (the newest wins).
    std::optional<engine::DeviceChange> pendingDeviceChange;
    // Before `song`, which counts its activities here until it is destroyed.
    ActivityLog activityLog;
    std::uint64_t latencyRunCounter = 0;
    // Invariant: declared before `song`, so the device keeps running while a Pass finishes.
    std::unique_ptr<LiveAudio> live;
    std::unique_ptr<OpenSong> song;
    // After `live` and `song`: destroyed first, while the device still runs to stop its Pass.
    std::unique_ptr<capture::LoopbackRun> latencyRun;
    // The run's outcome, held until the audio thread lets go of the plans and the Song is bound again.
    std::optional<core::Expected<capture::LoopbackMeasurement>> latencyOutcome;
    CalibrationState calibrationState;
    // The open Song is shown and not recorded as the Last Song yet.
    bool lastSongPending = false;
};
} // namespace overdub::ui
