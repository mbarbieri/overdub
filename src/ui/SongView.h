#pragma once

#include "core/Error.h"
#include "ui/EditPage.h"
#include "ui/ExportSheet.h"
#include "ui/InsertChain.h"
#include "ui/Intent.h"
#include "ui/OpenSong.h"
#include "ui/PeaksLookup.h"
#include "ui/PluginWindows.h"
#include "ui/RecordPage.h"
#include "ui/RunDialog.h"
#include "ui/Selection.h"
#include "ui/SongEdits.h"
#include "ui/TopBar.h"
#include "ui/TranscribePage.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace overdub::ui
{
class MainComponent;
class VideoScreen;

// The part of the main window that needs a Song: the Record, Edit and Transcribe pages, the Export
// sheet and the plugin editor windows, wired to one OpenSong. The window (ui/MainComponent.h) builds
// one when a Song opens and destroys it when the Song closes, so nothing in here sees a null Song.
// The Export sheet covers the whole window, so the window puts it among its own children while
// this object owns it. A callback that answers later (a chooser, a confirmation, camera access)
// holds a SafePointer to this object and is dropped once the Song has closed.
//
// run() is the Song group's one handler (ADR 0008): an exhaustive visit into the private methods
// below, which keep every side effect a gesture has. MainComponent::run has asked
// ui/Availability.h first, so OpenSong refuses nothing here; the two paths that reach OpenSong
// without it (a committed arrow-key burst, the camera access answer) ask it themselves. A gesture
// that does nothing returns an Error logged at debug and never presented.
//
// `song` and `window` must outlive this object. Message thread only.
class SongView final : public juce::Component
{
    OpenSong& openSong;
    MainComponent& window;

public:
    SongView (OpenSong& song, MainComponent& window);
    ~SongView() override;

    OpenSong& currentSong() const { return openSong; }

    IntentResult run (const SongIntent& intent);
    // Shows the Song on the pages (the window's mode picks the visible one) and fills the top
    // bar's Song fields.
    void refresh (TopBarState& topBar);
    // Commits due arrow-key bursts and polls the Song (OpenSong::poll), presenting its Errors.
    void poll (song::SongPackage::Clock::time_point now);
    // One poll of the engine's peaks for the Mixer's and the Record rows' meters.
    void showMeters();
    // The peaks the meters show, as the last showMeters took them. Reading them takes no peak.
    const engine::MeterPeaks& shownMeters() const { return shownPeaks; }
    // Shows the frame heard `refreshNs` after `nowHostNs` on the Edit page's Video Preview and the
    // Record stage, each while it shows playback in its mode.
    void refreshVideo (std::uint64_t nowHostNs, std::uint64_t refreshNs);
    // Esc during a grip drag, the focused fader's keys, and Space in Record mode; true when the key
    // was used. In Record mode a second Space within the window's doubleTapInterval, with no other
    // Intent run in between, runs record_again, so a single Space while stopped plays only once that
    // interval has passed (poll).
    bool handleKey (const juce::KeyPress& key, song::SongPackage::Clock::time_point now);
    // A mouse down on `clicked`: a focused fader or pan elsewhere loses its focus.
    void releaseFocusOutside (const juce::Component* clicked);
    // The mode changed: no fader or pan keeps its focus.
    void releaseFocus();
    // Commits the Mixer's and the Record page's pending arrow-key bursts.
    void commitKeyBursts();
    // Starts converting the Song to `toRate` (the App group's convert_sample_rate).
    IntentResult convertSampleRate (int toRate);
    // True while a Separation or a conversion runs: the window's modal run dialog shows.
    bool runShowing() const { return openSong.isSeparating() || openSong.isConverting(); }
    // Shows the running Separation's or conversion's progress on the dialog.
    void showRun (RunDialog& dialog) const;
    // True while the Export sheet shows (show_export). It is modal: it takes every click and key.
    bool isExportSheetShown() const { return exportSheetShown; }
    // The Selection's id when it is of this kind and the Song has it (ui/Selection.h).
    std::optional<song::Id> selected (SelectionKind kind) const;
    // What backspace deletes in the window's mode (ui::deleteTarget).
    std::optional<Selection> deleteTarget() const;
    // The Loop start [ marked at the playhead, until ] makes the Loop or Esc cancels it.
    std::optional<song::SampleCount> loopStartPending() const { return pendingLoopStart; }

    void resized() override;

    // Children are public so tests can click them and check what shows.
    RecordPage recordPage;
    EditPage editPage;
    TranscribePage transcribePage;
    ExportSheet exportSheet;
    PluginWindows pluginWindows;

private:
    void wirePages();

    // The Error the edit's Song operation or OpenSong handled when it was not applied.
    IntentResult applyEdit (core::Expected<song::Song> changed, const std::string& label);
    // A Mix's pending burst as its own undo step, through edit (not a nested run).
    void commitKeyBurst (MixFocus& mix);
    // The plain edit on the Song as it is now (ui/SongEdits.h), through applyEdit.
    IntentResult edit (const intent::Edit& edit);
    // A Song operation's Error (the Song as it is cannot take it), presented. Returns it.
    core::Error handleOperationError (const core::Error& error);
    // OpenSong's result, its Error presented (MainComponent::handleError).
    IntentResult presented (const core::Expected<void>& result);

    IntentResult record();
    // A new Pass at the most recent Pass's record point.
    IntentResult recordAgain();
    void spaceInRecordMode (song::SongPackage::Clock::time_point now);
    IntentResult undo();
    IntentResult redo();
    IntentResult seek (song::SampleCount sample);
    // Resumes Follow on the Edit and Transcribe pages alike.
    void resumeFollow (FollowResume reason);
    IntentResult jumpToPass (const song::Id& passId);
    IntentResult nudgePlayhead (Direction direction);
    // Adds an empty Track, Armed on the first input, as one undo step.
    IntentResult addTrack();
    void askToImport();
    IntentResult importFiles (const std::vector<core::AbsolutePath>& files);
    // The × in an Edit Track header: asks, then deletes the Track as one undo step.
    void askToDeleteTrack (const song::Id& trackId);
    IntentResult deleteTrack (const song::Id& trackId);
    IntentResult moveTrack (const song::Id& trackId, std::size_t toIndex);
    IntentResult setMonitoring (const song::Id& trackId, bool on);
    // A Song setting outside history (ui/SongSettings.h). set_input_channels takes only a choice the
    // device's inputs offer. Errors: withSongSetting's, presented; nothing is stored.
    IntentResult changeSetting (const intent::SongSetting& setting);
    // The active Loop and looping, outside history (song/LoopEdits.h).
    // Errors: song.loop_not_found, song.no_active_loop (presented).
    IntentResult setActiveLoop (const std::optional<song::Id>& loopId, bool looping);
    // One undo step "Transpose +3" (or "Transpose +3 −20 ct"); the same value again changes
    // nothing. Errors: song.transpose_out_of_range, song.transpose_cents_out_of_range (presented),
    // refusals.
    IntentResult setTranspose (song::Transpose transpose);
    // Not an undo step; the same value again tries failed renders again. Errors:
    // song.practice_speed_out_of_range (presented), refusals.
    IntentResult setPracticeSpeed (int speedPercent);
    // "Marker N" at the playhead, one undo step, without stopping playback.
    IntentResult addMarker();
    // Seeks to the Marker; outside Record mode it also becomes the Selection. None (the empty
    // strip) clears a selected Marker or Loop. Errors: song.marker_not_found (quiet), seek's
    // refusals.
    IntentResult selectMarker (const std::optional<song::Id>& markerId);
    // "Loop N" over the range, one undo step, without stopping playback; then selectLoop on it.
    // Errors: song.loop_empty (presented), refusals.
    IntentResult addLoop (song::SampleCount start, song::SampleCount end);
    IntentResult markLoopStart();
    // addLoop from the pending start to the playhead. Errors: ui.no_loop_start (presented).
    IntentResult markLoopEnd();
    // By mode (intent::SelectLoop). None clears the selected Loop and Marker.
    // Errors: song.loop_not_found (quiet), seek's and setActiveLoop's refusals.
    IntentResult selectLoop (const std::optional<song::Id>& loopId);
    // selectLoop on the previous or next Loop after the selected one (Edit) or the active one.
    IntentResult selectAdjacentLoop (Direction direction);
    IntentResult armCamera (bool armed);
    IntentResult cameraAccessAnswered (bool granted);
    IntentResult setCameraArmed (bool armed);
    IntentResult setCameraDevice (const std::string& cameraId);
    void showTrackMenu (const song::Id& trackId);
    IntentResult startSeparation (const song::Id& trackId);
    IntentResult cancelRun();
    IntentResult splitSelectedClip();
    IntentResult deleteSelection();
    IntentResult takeLaneClick (const song::Id& takeId, song::SampleCount at);
    IntentResult previewMix (const intent::PreviewMix& preview);
    IntentResult showExport (bool shown);
    // Shows or hides the Export sheet.
    void setExportSheetShown (bool shown);
    // The Song's package name: its default export file's name.
    std::string exportSongName() const;
    // What Export writes now, from the Song's choices (exportRequestFor, exportDestinationFor).
    exporting::ExportRequest exportRequest() const;
    IntentResult exportSong();
    // Cancels the running export; presents and returns how it ended.
    IntentResult cancelExport();
    // The ui.export_finished Notice for the file the last export wrote.
    void showExportFinished();
    IntentResult revealExport();
    void chooseExportFile (const juce::File& current);
    void chooseInsert (const song::Id& trackId);
    IntentResult addInsert (const intent::AddInsert& insert);
    IntentResult addInsert (const song::Id& trackId, const plugin::AvailableAudioUnit& plugin);
    IntentResult openInsertEditor (const song::Id& slotId);
    IntentResult closePluginWindow (const song::Id& slotId);
    IntentResult clearClipIndicator (const song::Id& trackId);
    void syncPluginWindows();
    void handleErrors (const std::vector<core::Error>& errors);
    void takeKeyboardFocus();

    // The Selection after picking `picked` of this kind in the window's mode (ui::selectionAfterPick).
    void pick (SelectionKind kind, const std::optional<song::Id>& picked);

    // A slot whose editor opens once its plugin is ready (just added, or clicked while loading).
    std::optional<song::Id> pendingEditorSlot;
    // Held by id: read through ui::resolvedSelection against the Song as it is now.
    std::optional<Selection> selection;
    std::optional<song::SampleCount> pendingLoopStart;
    // Whether the last refresh saw the Song playing: Follow resumes when playback starts. The engine
    // publishes playing from the audio thread, so a refresh is where a start shows.
    bool wasPlaying = false;
    bool exportSheetShown = false;
    engine::MeterPeaks shownPeaks;
    // Record mode's double-Space: the last Space that may be the first of two, and when a single
    // Space while stopped plays.
    std::optional<song::SongPackage::Clock::time_point> lastSpace;
    std::uint64_t intentsRunAtLastSpace = 0;
    std::optional<song::SongPackage::Clock::time_point> playAfterSpace;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SongView)
};
} // namespace overdub::ui
