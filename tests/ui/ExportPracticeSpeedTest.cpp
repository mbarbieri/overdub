#include "ui/ExportSheet.h"

#include "song/AudioFileDecode.h"
#include "ui/MainWindowFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>

// Export always plays the Song at 100% (ADR 0009): Practice Speed is for rehearsal only, and the
// Export sheet says it is ignored while it is not 100%.
using namespace overdub;
using namespace overdub::ui;
using namespace overdub::ui::testing;

namespace
{
constexpr int rate = 48000;

struct ExportFolder
{
    juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("overdub-export-practice-speed-" + juce::Uuid().toString());

    ExportFolder() { root.createDirectory(); }
    ~ExportFolder() { root.deleteRecursively(); }
};

void run (MainWindowFixture& f, SongIntent intent)
{
    REQUIRE (f.window->run (std::move (intent), Origin::control).has_value());
}

// Ticks the window, as its timer does, until every Practice Speed render is heard.
void tickUntilPracticeRendered (MainWindowFixture& f)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (30);
    while (f.openSong->listening().renders().isPracticeRendering() && std::chrono::steady_clock::now() < deadline)
    {
        f.window->tick();
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }
    REQUIRE_FALSE (f.openSong->listening().renders().isPracticeRendering());
}

void tickUntilExported (MainWindowFixture& f)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (30);
    while (f.openSong->isExporting() && std::chrono::steady_clock::now() < deadline)
    {
        f.runBlocks (1);
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    REQUIRE_FALSE (f.openSong->isExporting());
}
} // namespace

TEST_CASE ("an export at Practice Speed 80% writes the Song at 100%: a 2 s Backing Track exports 2 s long", "[ui][export][practice_speed]")
{
    ExportFolder folder;
    MainWindowFixture f { song::testing::FixtureSongBuilder().backingTrack ("Band", 2.0, 440.0).build() };
    run (f, SongIntent { intent::SetPracticeSpeed { 80 } });
    tickUntilPracticeRendered (f);
    REQUIRE (f.openSong->listening().renders().heardPracticeSpeed() == 80);

    const auto destination = folder.root.getChildFile ("Song.wav");
    setExportDestination (*f.window, destination);
    run (f, SongIntent { intent::Export {} });
    tickUntilExported (f);

    REQUIRE (f.openSong->lastExportedFile() == destination);
    const auto exported = song::decodeAudioFile (destination, rate);
    REQUIRE (exported.has_value());
    // At 80% playback is 2 s × 100 / 80 = 2.5 s long; the export is the Song's own 2 s.
    CHECK (exported->audio.getNumSamples() == 2 * rate);
    CHECK (f.openSong->listening().practiceSpeed() == 80);
}

TEST_CASE ("the Export sheet says Practice Speed is ignored while it is not 100%, and nothing at 100%", "[ui][export][practice_speed]")
{
    MainWindowFixture f;
    auto& sheet = openExportSheet (*f.window);
    CHECK_FALSE (isShown (sheet.practiceSpeedNote));

    run (f, SongIntent { intent::SetPracticeSpeed { 80 } });
    REQUIRE (isShown (sheet.practiceSpeedNote));
    CHECK (sheet.practiceSpeedNote.getText() == "Practice Speed is ignored; Export plays at 100%");
    CHECK (sheet.getLocalBounds().contains (sheet.practiceSpeedNote.getBounds()));
    CHECK_FALSE (sheet.practiceSpeedNote.getBounds().intersects (sheet.cancelButton.getBounds()));
    CHECK (sheet.exportButton.isEnabled());

    run (f, SongIntent { intent::SetPracticeSpeed { 100 } });
    CHECK_FALSE (isShown (sheet.practiceSpeedNote));
}
