#pragma once

#include "capture/Camera.h"
#include "capture/PassRecorder.h"
#include "core/Error.h"
#include "engine/Engine.h"
#include "export/MixExport.h"
#include "export/MovieExport.h"
#include "plugin/AudioUnitLoader.h"
#include "plugin/InsertHost.h"
#include "song/PracticeSpeed.h"
#include "song/SeparationRun.h"
#include "song/SongPackage.h"
#include "ui/Activity.h"
#include "ui/ExportRun.h"
#include "ui/Intent.h"
#include "ui/Listening.h"
#include "video/FrameSelection.h"
#include "video/VideoPlayback.h"

#include <juce_core/juce_core.h>

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// One open Song bound to the live engine. It owns the package and the Song's plugins
// (plugin::InsertHost), keeps the engine playing what is heard (heard(): reloaded after every
// change, or only Engine::setMix when just the mix changed), and runs at most one activity at a time
// (ui/Activity.h).
//
// Invariants:
// - It refuses nothing. What may run now is ui/Availability.h's answer, which MainComponent::run
//   asks before any handler calls in here. Starting an activity while another runs is a broken
//   invariant (an OVERDUB_CHECK) and does nothing.
// - Every Pass it starts is finished by it, without waiting for the camera on the message thread
//   (AVFoundation may take seconds to complete a movie): poll() finishes the Pass once the movie is
//   complete. Until then isRecording() stays true and the Song and the engine's plan stay as the
//   Pass started. Detaching the audio waits for the audio thread only; destroying the OpenSong
//   waits for the movie and finishes the Pass.
// - During an export, the ExportRun (ui/ExportRun.h) has custody of the plugins: the engine plays an
//   empty Song, so no plan the audio thread renders holds them while the export renders its own
//   plan of the same graph (engine/SharedInsertNode.h). Edits change the Song but not the engine
//   until the export ends.
// - The Song's rate is fixed (ADR 0004 amendment): a device at another rate is not used, and when
//   the Song's rate changes the audio is detached at once, so nothing plays the Song at the wrong
//   speed.
// - Plugin crash recovery (ADR 0002 amendment): a crashed plugin's nodes pass audio through at
//   once; the plan is rebuilt without it after the Pass, and it reloads once no Pass or export runs.
// - Video Take playback follows ADR 0003's pull model: playbackClock() is what the engine says
//   about the transport now. A Separation (ADR 0007) runs the helper with the Song locked.
// - The camera, Monitoring, the Practice Speed and Transcribe mode are outside the Song's history.
//   Transpose, Practice Speed and the octave shift play offline renders that ui::Listening makes
//   (ADR 0009, ADR 0010).
//
// Message thread only.
namespace overdub::ui
{
// The audio an OpenSong plays and records through. A null engine means no device is open.
struct AudioBinding
{
    engine::Engine* engine = nullptr;
    capture::RecordLatency latency;
    // The device's active input channel names, in the order process() receives them.
    std::vector<std::string> inputChannelNames;
    // The output device's name: with the camera's id, the key of this machine's camera calibration.
    std::string outputDeviceName = {};
    // The device's sample rate in Hz; 0 when it reports none (taken to be the Song's). A device at
    // another rate than the Song's is not used (ADR 0004 amendment).
    int sampleRate = 0;
    // The rates the device offers, in Hz: whether the mismatch can be fixed in Settings.
    std::vector<int> offeredSampleRates = {};
};

class OpenSong
{
public:
    // Loads the Song into the engine, with Monitoring on for no Track, at the Song's playhead, and
    // starts loading its plugins through `instantiate` (none load when it is empty). Its activities
    // are counted in `sharedActivityLog` (the Workspace's, which must outlive it), or in its own
    // when null.
    OpenSong (std::unique_ptr<song::SongPackage> package, AudioBinding audio, plugin::Instantiator instantiate = {}, ActivityLog* sharedActivityLog = nullptr);
    // detachAudio() (errors logged), then the package captures the plugins' state and writes what
    // is pending as it closes.
    ~OpenSong();

    OpenSong (const OpenSong&) = delete;
    OpenSong& operator= (const OpenSong&) = delete;

    const song::Song& song() const { return package_->song(); }
    song::SongPackage& package() { return *package_; }
    const song::SongPackage& package() const { return *package_; }
    const AudioBinding& audio() const { return binding; }

    // Binds a (new) engine: loads the Song and seeks to its playhead. Call detachAudio() first, and
    // only once the previously bound engine has stopped rendering (its device closed or the engine
    // destroyed, as MainWindow does): the plugins are re-prepared here for the new device shape.
    // A device at another rate than the Song's is not bound (see audioProblem()).
    void attachAudio (AudioBinding audio);
    // Why the Song has no audio: ui.no_audio_device (no device is open), or ui.sample_rate_mismatch
    // (song_rate, device_rate: the device runs at another rate, so it is not used). None when the
    // engine is bound. Not logged here.
    std::optional<core::Error> audioProblem() const;
    // Finishes a running Pass (waiting for the audio thread), stops the transport and leaves the
    // engine an empty Song. Returns the finishing errors, not logged.
    std::vector<core::Error> detachAudio();

    // A new loopback calibration for the bound device: the next Pass is placed with it. The engine and
    // its plan are untouched. A running Pass keeps the latency it started with.
    void setCalibrationOffset (song::SampleCount offsetSamples) { binding.latency.calibrationOffsetSamples = offsetSamples; }

    ActivityKind activityKind() const { return kindOf (activity); }
    const ActivityLog& activities() const { return activityLog; }

    // True from record() until poll() (or detachAudio(), when the movie is complete) has finished the Pass (its movie completed).
    bool isRecording() const { return std::holds_alternative<PassActivity> (activity); }
    // True while isRecording() but the audio thread has ended the Pass: nothing is captured any more,
    // the Pass is only being saved (its movie completing).
    bool isSavingPass() const;
    // The number of the Pass being recorded (from 1); 0 when not recording.
    int recordingPassNumber() const;
    bool isPlaying() const;
    song::SampleCount position() const;
    // The transport as the video sees it: playing, position, the latest anchor and the device's
    // output latency (stopped at the Song's playhead without audio).
    video::PlaybackClock playbackClock() const;
    // The Song's Video Take playback (movie timings, the frame decoder).
    video::VideoPlayback& videoPlayback() { return playback; }

    // Starts a Pass from the playhead (and the transport, if stopped). With pre-roll, the Pass waits
    // for its record point, the playhead: only from there on is input captured.
    // Errors: audioProblem()'s, or PassRecorder::start's (capture.nothing_armed, ...).
    core::Expected<void> record();
    // A new Pass at the record point of the Song's most recent Pass. During a Pass, stops it and
    // starts the new one once poll() has finished it.
    // Errors: record()'s. The Song has a Pass, or one runs (ui/Availability.h refuses it otherwise).
    core::Expected<void> recordAgain();
    // The record point while a Pass waits for it during pre-roll; none otherwise.
    std::optional<song::SampleCount> preRollRecordPoint() const;
    // The running Pass's record point once its capture has begun; none otherwise.
    std::optional<song::SampleCount> runningPassStart() const;
    // Stops the transport and asks the audio thread to end a running Pass.
    void stop();
    // Plays, or stops (as stop()) when playing or recording. Does nothing without audio.
    void playOrStop();
    // To the start of the Song; ends a running Pass (as stop()).
    void rewind();
    // Moves the playhead to this Song sample (0 or later).
    void seek (song::SampleCount sample);

    // Errors: SongPackage::undo / redo's (song.history_empty when there is no step).
    core::Expected<void> undo();
    core::Expected<void> redo();

    // An undoable change (Edit mode's Clip operations): one history step named `label`, then the
    // engine plays the changed Song.
    // Errors: SongPackage::edit's.
    core::Expected<void> edit (song::Song changed, std::string label);

    // The engine plays this Song's mix (a Mixer gesture in progress) without changing the Song or
    // its history; does nothing without audio or unless it differs from the Song only in its mix.
    // A finished gesture is an edit(); an abandoned one previews song() again.
    void previewMix (const song::Song& candidate);
    // Each Mixer strip's peak since the previous call (Engine::takeMeterPeaks); none without audio.
    engine::MeterPeaks meterPeaks();

    // The peaks of a Clip's source from the package's cache (rebuilt there when missing), kept
    // here once read. When they cannot be had, the Error is logged once (warn) and the result has
    // no channels: the Clip is drawn without a waveform.
    const song::Peaks& peaks (const song::ClipSource& source);

    // Adds this AU at the end of the Track's Insert Chain (the Master's for an empty trackId) as
    // one undo step; it is heard once it has loaded. Returns the new slot's id.
    // Errors: song.track_not_found, SongPackage::edit's.
    core::Expected<song::Id> addInsert (const song::Id& trackId, const plugin::AvailableAudioUnit& plugin);
    // A plugin's state may have changed without a parameter report (its editor window closed):
    // schedules the debounced song.json write, which captures every plugin's state. No undo step.
    void notePluginStateChanged();
    // Whether the slot's plugin is loading, ready or failed; none for a slot not in the Song (but
    // one removed during an export, hosted until it ends).
    std::optional<plugin::InsertStatus> insertStatus (const song::Id& slotId) const { return inserts.status (slotId); }
    plugin::InsertHost& insertHost() { return inserts; }

    // Starts exporting the request; `now` starts ExportRun::audioTimeout.
    // Errors: ui.no_video_take (an MP4 without a Video Take of the Song),
    // export.folder_missing (the destination's folder does not exist; it is not created), and
    // without audio ui.export_plugin_crashed (ExportRun's).
    core::Expected<void> startExport (exporting::ExportRequest request, song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());
    // Cancels the running export (ExportRun::cancel) and the engine plays the Song again. Returns how
    // it ended: ui.export_cancelled, the render's own Error when it failed before it heard the stop,
    // or none when it had written its file already (kept, as lastExportedFile) or none ran.
    std::optional<core::Error> cancelExport();
    ExportPhase exportPhase() const;
    bool isExporting() const { return std::holds_alternative<ExportActivity> (activity); }
    // The fraction of the running export written, 0..1 (0 while it waits for the audio).
    double exportProgress() const;
    // The file the last export wrote, once it finished; none before (or after one failed).
    const std::optional<juce::File>& lastExportedFile() const { return lastExport; }

    // Stores a change of the Song's settings outside history (song.json, no undo step), from
    // ui::withSongSetting (ui/SongSettings.h) or song::setActiveLoop (song/LoopEdits.h); the engine then
    // follows what is heard (hearChange). Nothing is stored when the Song is unchanged; the change's
    // Error changes nothing.
    core::Expected<void> changeSettings (core::Expected<song::Song> changed);

    // Transcribe mode (ADR 0010). While transcribing, the engine plays the Transcribe Mix
    // (song::withTranscribeMix); otherwise the Song's own mix. The window sets it as its mode changes;
    // it is not in the Song.
    void setTranscribing (bool transcribing);

    // The camera Video Takes are recorded from (not owned; it must outlive this OpenSong, or be
    // detached with null first) and the camera calibration file. Opens the camera when the Song's
    // camera is Armed. Errors: the camera's open() Errors (the camera is then disarmed).
    core::Expected<void> attachCamera (capture::Camera* camera, juce::File calibrationFile);
    // Arms (opening the Song's chosen camera, or the default one, which then becomes the choice) or
    // disarms (closing it) the camera. Without a camera, arming does nothing.
    // Errors: the camera's open() Errors (the camera stays disarmed).
    core::Expected<void> setCameraArmed (bool armed);
    // Chooses the camera (reopened when Armed).
    // Errors: the camera's open() Errors (the camera is then disarmed).
    core::Expected<void> setCameraDevice (const std::string& cameraId);
    // The cameras on offer, as listed when the camera was attached, armed or chosen.
    const std::vector<capture::CameraDevice>& cameraDevices() const { return cameras; }
    // The live feed (a CALayer*) while the camera is Armed and open; null otherwise.
    void* cameraPreviewLayer() const;

    // Monitoring is transient (not in the Song): hearing an Armed Track's live input. The engine is
    // given the monitored Tracks with the Song.
    void setMonitoring (const song::Id& trackId, bool on);
    bool isMonitoring (const song::Id& trackId) const { return monitored.contains (trackId); }
    const std::set<song::Id>& monitoredTracks() const { return monitored; }

    // One Backing Track import per file (SongPackage::importBackingTracks).
    std::vector<core::Expected<song::Id>> importFiles (const std::vector<juce::File>& files);

    // The model and helper a Separation uses (none by default: Separation is unavailable).
    void setSeparationTools (song::SeparationTools tools) { separationTools = std::move (tools); }
    // Starts separating the Track's Backing Track. Does nothing while one runs.
    // Errors: song::SeparationRun::start's.
    core::Expected<void> startSeparation (const song::Id& trackId, song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());
    bool isSeparating() const { return std::holds_alternative<SeparationActivity> (activity); }
    // Cancels the running Separation (song::SeparationRun::cancel: the helper is killed, its
    // output deleted, the Song unchanged) and reloads the engine. Nothing when none runs.
    void cancelSeparation (song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());
    // The running Separation's progress and source file name; empty when none runs.
    song::SeparationProgress separationProgress() const;
    std::string separationSourceName() const;

    // Starts converting the Song to `toRate`. Does nothing while one runs.
    // Errors: song::SampleRateConversionRun::start's.
    core::Expected<void> startSampleRateConversion (int toRate, song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());
    bool isConverting() const { return std::holds_alternative<ConversionActivity> (activity); }
    // Stops the running conversion (its files deleted, the Song unchanged). Nothing when none runs.
    void cancelSampleRateConversion (song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());
    // The running conversion's fraction done (0..1) and target rate; 0 when none runs.
    double conversionFraction() const;
    int conversionTargetRate() const;
    // True once after the Song's rate changed: the audio is detached and should be opened again at
    // the Song's rate.
    bool takeSampleRateChanged() { return std::exchange (sampleRateChanged, false); }

    // What playback hears of the Song (ui/Listening.h): the heard Song, Loop, band filter and
    // octave-shifted Track.
    Heard heard() const { return listening_.heard (song()); }
    // Transcribing, the Practice Speed and the renders playback uses.
    const Listening& listening() const { return listening_; }
    // Playback is not at the Song's Transpose yet, or renders for it are being made.
    bool isTransposing() const { return listening_.isTransposing (song()); }

    // Sets the Practice Speed. The same value again tries its failed renders again. While a Loop is
    // heard it is also that Loop's Practice Speed, outside history.
    // Errors: song.practice_speed_out_of_range.
    core::Expected<void> setPracticeSpeed (int speedPercent);

    // Call regularly (window timer): advances the running activity and the Listening Renders, rebuilds
    // the plan when a plugin loaded or changed its latency (not during a Pass), saves what is due and
    // handles plugin crashes. Returns the errors, not logged.
    std::vector<core::Error> poll (song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());

private:
    // Syncs the InsertHost with the Song and loads it into the engine. While an export runs, the
    // ExportRun follows the Song instead and the engine keeps its empty Song; after it, endExport reloads.
    void reloadEngine();
    // Whether the audio thread no longer renders a plan that holds the plugins (none without audio).
    bool audioLetGoOfPlugins() const;
    // When the ExportRun says it ended: ends the export, reloads the engine and keeps its file.
    // Returns its Error; none (nothing done) while it runs.
    std::optional<core::Error> endExportIfEnded (std::optional<ExportEnd> end);
    // Advances a running Separation; once it ends, reloads the engine and returns its Error.
    std::optional<core::Error> advanceSeparation (song::SongPackage::Clock::time_point now);
    // After the Song or the listening state changed from `before`: the engine plays heard() (nothing
    // when it is unchanged, Engine::setMix when only the heard mix changed and the octave-shifted
    // Track did not, else reloadEngine), and the renders follow.
    void hearChange (const Heard& before);
    // Neither a Pass, a Separation nor a conversion runs.
    bool practiceSpeedMayChange() const;
    // Advances a running conversion; once it ends, updates the engine and returns its Error.
    std::optional<core::Error> advanceConversion (song::SongPackage::Clock::time_point now);
    // After a history change: detaches the audio when the rate changed since `before`, else
    // hearChange.
    void updateEngine (const Heard& before);
    // Nothing runs; an OVERDUB_CHECK otherwise.
    bool nothingRuns() const;
    // Every change of `activity` goes through these two, which count it in the ActivityLog.
    void beginActivity (Activity started);
    void endActivity (std::optional<std::string> errorCode);
    // record() with its record point, and whether the transport plays on through it.
    core::Expected<void> startPass (song::SampleCount recordPoint, bool playing);
    // Stops the transport at `recordPoint` and starts a Pass there. The Song has a Pass.
    core::Expected<void> recordAgainFrom (song::SampleCount recordPoint);
    // Ends the running Pass (one must run) with what its recorder finished.
    std::vector<core::Error> finishPass (capture::FinishedPass finished);
    // The crashes the InsertHost heard since the last poll, as Notice errors, after the export's Error
    // when they end it.
    std::vector<core::Error> handleCrashes();
    // Lists the cameras again once the camera reports a change; the Armed camera gone is disarmed now,
    // or after the Pass.
    std::vector<core::Error> handleCameraChanges();
    void disarmLostCamera();
    void capturePluginState (song::Song& song);
    // Opens the Song's chosen camera when it is Armed, closes it otherwise. On failure the Song's
    // camera is disarmed and the Error returned.
    core::Expected<void> syncCamera();
    capture::SampleCount cameraCalibrationSamples (const std::string& cameraId) const;
    static int blockSizeOf (const AudioBinding& audio);

    ActivityLog ownActivityLog;
    ActivityLog& activityLog;
    std::uint64_t activityCounter = 0;
    std::unique_ptr<song::SongPackage> package_;
    song::SeparationTools separationTools;
    bool sampleRateChanged = false;
    // After package_: destroyed first, once the destructor has captured its state and unhooked it.
    plugin::InsertHost inserts;
    AudioBinding binding;
    std::set<song::Id> monitored;
    std::map<song::Id, song::Peaks> peaksByMediaId; // media is immutable, so entries never go stale
    capture::Camera* camera = nullptr;
    juce::File cameraCalibrationFile;
    std::vector<capture::CameraDevice> cameras;
    // Set while a device at another rate than the Song's is attached.
    std::optional<core::Error> rateMismatch;
    // Record Again ran during a Pass: poll() starts the next Pass once that one is finished.
    bool recordAgainAfterPass = false;
    video::VideoPlayback playback;
    std::optional<juce::File> lastExport;
    // Before `activity`: a run reads only its own files, never the package.
    Listening listening_;
    // Last: destroyed first, so a running export stops rendering before the plugins and the package
    // go, and a running Separation (its helper killed, its output folder deleted) or conversion (its
    // files deleted) is cancelled before the package.
    Activity activity;
};
} // namespace overdub::ui
