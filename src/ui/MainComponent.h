#pragma once

#include "core/Error.h"
#include "ui/Availability.h"
#include "ui/DoubleClickInterval.h"
#include "ui/Intent.h"
#include "ui/OpenSong.h"
#include "ui/Pages.h"
#include "ui/RunDialog.h"
#include "ui/SongView.h"
#include "ui/TopBar.h"
#include "ui/UserMessages.h"
#include "ui/WindowSettings.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The main window's content: the top bar over the current mode's page, the Export sheet while it
// shows, the Notice line, and Alerts.
//
// run (ADR 0008) is the one entry for an Intent (ui/Intent.h), from a key, the top bar, the Edit
// menu, a page or the control socket. It routes the Window group here, the Song group to the
// SongView and the App group to runAppIntent, which the ui::Workspace sets. An Intent refused by
// what runs (ui/Availability.h) reaches no handler. It returns what the handler did or the Error it
// handled.
//
// A focused Mixer or Record row fader commits its burst of arrow presses as its own undo step
// before run() runs any Intent that does not run per frame, so no other edit lands inside it.
//
// The Song-bound part (ui/SongView.h: the pages and plugin editor windows) exists only while a
// Song is open; setOpenSong builds it and destroys it.
//
// Every 30 ms (and from tick() in tests) it polls the open Song and presents queued messages:
// Notices at once, Alerts only when no Pass runs (ADR 0006).
namespace overdub::ui
{
class MainComponent final : public juce::Component, private juce::Timer
{
public:
    static constexpr int pollIntervalMs = 30;

    MainComponent();
    ~MainComponent() override;

    // The open Song, or null for none. Not owned; it must outlive its use here, until
    // setOpenSong is called again.
    void setOpenSong (OpenSong* song);
    OpenSong* currentSong() const { return songContent != nullptr ? &songContent->currentSong() : nullptr; }
    // The Song-bound content; null while no Song is open.
    SongView* songView() const { return songContent.get(); }

    Mode mode() const { return currentMode; }
    // Whether Transcribe mode's right column shows (set_transcribe_column_visible, I), remembered
    // per Mac in the window settings file.
    bool isTranscribeColumnVisible() const { return windowSettings.transcribeColumnVisible; }
    // Reads the window settings from `file` (ui/WindowSettings.h) and writes them there whenever
    // they change; an empty file: neither read nor written. An unreadable file is logged (warn)
    // and the defaults are kept.
    void useWindowSettingsFile (const juce::File& file);

    IntentResult run (const Intent& intent, Origin origin = Origin::user);
    // How many Intents run has run, every one counted, per-frame ones too (GestureCensusTest).
    std::uint64_t intentsRun() const { return intentRunCount; }
    // What runs now, and the refusal run would answer the op with (its default fields), none when
    // it may run: what a control reads to show itself unavailable.
    Running running() const;
    // What the keys' Intents depend on now (intentForKey).
    KeyContext keyContext() const;
    std::optional<Refusal> refusalOf (std::string_view op) const { return ui::refusalOf (op, running()); }
    // Before opening a dialog whose answer runs the op: false after presenting or logging its
    // refusal as run would.
    bool mayRun (std::string_view op);
    // Logs the Error at debug and returns it, never presenting it: what a gesture that did nothing
    // returns (the UI shows it as unavailable, or it changes nothing).
    IntentResult quietError (core::Error error);

    // Logs the Error once (warn for a Notice, error for an Alert) and presents it by its tier.
    void handleError (const core::Error& error);
    // Presents a Notice-tier code that was already logged where it arose (e.g. song.history_dropped),
    // with the fields its sentence names.
    void showNotice (const std::string& code, core::Fields fields = {});

    // One poll at `now` (OpenSong::poll): finish a stopped Pass, write a due song.json, refresh,
    // present messages.
    void tick (song::SongPackage::Clock::time_point now = song::SongPackage::Clock::now());
    // One display refresh: shows the frame heard `refreshNs` after `nowHostNs` on the screens
    // that show playback.
    void refreshVideo (std::uint64_t nowHostNs, std::uint64_t refreshNs = defaultRefreshNs);
    static constexpr std::uint64_t defaultRefreshNs = 16'666'667; // 60 Hz

    // True while Edit mode shows the Video Preview (EditPage::isVideoPreviewShown).
    bool isVideoPreviewShown() const { return songContent != nullptr && currentMode == Mode::edit && songContent->editPage.isVideoPreviewShown(); }
    // Shows the open Song's current state.
    void refresh();
    // The Notice the Notice line shows now (none while it is hidden), how many Notices were shown
    // up to it (so showing the same one again is seen), and the Intent its action button runs
    // (none: it hides on its own, NoticeLine::hidesAtMs).
    struct ShownNotice
    {
        UserMessage message;
        std::uint64_t counter = 0;
        std::optional<Intent> action;
    };
    std::optional<ShownNotice> noticeShown() const { return noticeLine.isVisible() ? notice : std::nullopt; }
    // The Alerts shown and not closed yet, by the user or by dismiss_alerts, oldest first.
    std::vector<UserMessage> alertsShown() const;
    // The Alerts the running Pass holds back until it stops, oldest first.
    std::vector<UserMessage> alertsDeferred() const { return messages.deferredAlerts(); }

    bool keyPressed (const juce::KeyPress& key) override;
    // Every mouse down in the window, children's included: one outside the Mixer's (or the Record
    // page's) focused control releases its focus.
    void mouseDown (const juce::MouseEvent& event) override;
    void resized() override;
    void paint (juce::Graphics& g) override;

    // Injection points (ADR 0005 UI amendment); defaults use native dialogs.
    // Asks for audio files to import and calls back with them (none when cancelled).
    std::function<void (std::function<void (std::vector<juce::File>)>)> chooseFilesToImport;
    // Asks the question with Delete and Cancel and calls back with whether Delete was chosen.
    std::function<void (const juce::String& question, std::function<void (bool confirmed)>)> confirmTrackDelete;
    // Shows an Alert, a modal dialog with this sentence and an OK button, and calls `closed` once
    // the user closes it. Returns what closes it as OK does, which is harmless after the user
    // closed it. The window owns what it returns until the Alert closes (default:
    // juce::AlertWindow::showScopedAsync, whose ScopedMessageBox it keeps).
    using CloseAlert = std::function<void()>;
    std::function<CloseAlert (const juce::String& sentence, std::function<void()> closed)> showAlert;
    // "+ Insert": the AU effects to offer (AudioUnitLoader::findEffects in the app; none by default),
    // and how the user picks one: calls back with the index picked, or none when dismissed (default: a
    // pop-up menu by name).
    std::function<std::vector<plugin::AvailableAudioUnit>()> listInsertPlugins;
    std::function<void (const std::vector<plugin::AvailableAudioUnit>&, std::function<void (std::optional<std::size_t>)>)> chooseInsertPlugin;
    // A Track row's menu: how the user picks an item; calls back with the index picked, or none when
    // dismissed (default: a pop-up menu, disabled items greyed out).
    std::function<void (const std::vector<TrackMenuItem>&, std::function<void (std::optional<std::size_t>)>)> chooseTrackMenuItem;
    // Camera access before arming: calls back with whether the app may use the camera (default:
    // capture::requestCameraAccess, the system prompt).
    std::function<void (std::function<void (bool granted)>)> askCameraAccess;
    // Export: asks where to save, starting from the current destination, and calls back with the file
    // (none when cancelled; default: a native save dialog). Reveal in Finder shows the file (default:
    // juce::File::revealToUser). New Songs export into exportFolder.
    std::function<void (juce::File current, std::function<void (std::optional<juce::File>)>)> chooseExportDestination;
    std::function<void (const juce::File&)> revealInFinder;
    juce::File exportFolder = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Overdub");
    // The time a key press happens (the Mixer's arrow-key bursts); tests set a fixed one.
    std::function<song::SongPackage::Clock::time_point()> clock = [] { return song::SongPackage::Clock::now(); };
    // How soon a second Space makes a double-Space in Record mode; tests set a fixed one.
    std::function<std::chrono::milliseconds()> doubleTapInterval = systemDoubleClickInterval;
    // The App group's owner (the ui::Workspace): runs every AppIntent that run is given, and says
    // whether its loopback latency calibration runs.
    std::function<IntentResult (const AppIntent&)> runAppIntent;
    std::function<bool()> calibrationRunning;
    // The File menu's New Song and Open, offered on the no-Song page.
    std::function<void()> onNewSong;
    std::function<void()> onOpenSong;
    // The connected control clients' process names (control::Server::clientProcesses), which the
    // top bar shows from the next poll.
    std::vector<std::string> controllingProcesses;

    // Children are public so tests can click them and check what shows.
    TopBar topBar;
    NoSongPage noSongPage;
    NoticeLine noticeLine;
    RunDialog runDialog;
    // Shows every child's setTooltip text after the hover delay; JUCE shows none without one. A child,
    // so it finds only this window's components.
    juce::TooltipWindow tooltipWindow { this };
    // False in tests: plugin editor windows (of Songs opened after it is set) are built, never put
    // on the desktop.
    bool showPluginWindowsOnDesktop = true;

private:
    void timerCallback() override { tick(); }

    IntentResult runApp (const AppIntent& intent);
    IntentResult runWindow (const WindowIntent& intent);
    // The Intent's refusal, or what its owner's handler did.
    IntentResult dispatch (const Intent& intent, const std::string& op);
    IntentResult refused (Refusal refusal);
    void showMode (Mode mode);
    IntentResult setTranscribeColumnVisible (bool visible);
    void post (UserMessage message);
    void presentMessages();
    void showAlertNow (const UserMessage& message, const juce::String& sentence);
    void alertClosedByUser (std::uint64_t alertId);
    IntentResult dismissAlerts();
    void onVBlank (double timestampSeconds);
    bool passRunning() const { return songContent != nullptr && songContent->currentSong().isRecording(); }
    // True while the modal run dialog shows: a Separation or a conversion runs.
    bool runShowing() const { return songContent != nullptr && songContent->runShowing(); }

    Mode currentMode = Mode::record;
    WindowSettings windowSettings;
    juce::File windowSettingsFile;
    UserMessageQueue messages;
    std::optional<ShownNotice> notice;
    struct OpenAlert
    {
        std::uint64_t id = 0;
        UserMessage message;
        CloseAlert close;
    };
    std::vector<OpenAlert> openAlerts;
    std::uint64_t alertsEverShown = 0;
    std::uint64_t noticesEverShown = 0;
    std::uint64_t intentRunCount = 0;
    // Null while no Song is open.
    std::unique_ptr<SongView> songContent;
    std::optional<double> lastVBlankSeconds;
    // Last: it calls back into this object until it is destroyed.
    juce::VBlankAttachment vblank;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

// What the window runs once it opens: reopen_last_song, unless `skipLastSong` (Shift held at
// launch), which runs nothing and keeps the Last Song recorded. The caller reads the modifier.
void reopenLastSongAtLaunch (MainComponent& content, bool skipLastSong);
} // namespace overdub::ui
