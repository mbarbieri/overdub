#pragma once

#include "core/Error.h"
#include "ui/Activity.h"
#include "ui/Intent.h"

#include <optional>
#include <string>
#include <string_view>

// Which Intents may run now: the one answer MainComponent::run checks before it dispatches, and
// every control, menu item and dialog opener reads to show itself unavailable. The table is in
// Availability.cpp; AvailabilityTest pins every row.
//
// This is the only gate: what an Intent's handler calls (ui::OpenSong) refuses nothing. Window ops
// other than under the run dialog are never refused.
namespace overdub::ui
{
// What runs in the app, as the refusals read it.
struct Running
{
    // The open Song's activity; none while no Song is open, when no Song op is refused (each
    // answers ui.no_song_open).
    std::optional<ActivityKind> song;
    // A loopback latency calibration (the Workspace's), which runs beside an export only.
    bool calibrating = false;
    // The open Song has no Pass: record_again has no record point while no Pass runs either.
    bool songHasNoPass = false;
    // The open Song's playback is not at its Transpose yet (OpenSong::isTransposing): record,
    // record_again, export and show_export wait for it.
    bool transposing = false;
    // The open Song is set to a Practice Speed other than 100% (Listening::isAtPracticeSpeed): a
    // Pass would put its Takes on a stretched timeline (ADR 0009).
    bool atPracticeSpeed = false;
    // The window shows Transcribe mode: the Clip edits and nudge are refused (ui.transcribing).
    bool transcribing = false;
    // The window shows Record mode: the Marker edits are refused (ui.record_mode).
    bool recordMode = false;
};

struct Refusal
{
    core::Error error;
    // Shown as its Notice; otherwise logged at debug.
    bool presented = false;
};

// The refusal of the op with its default fields (show_settings shows the window), none when it
// may run.
std::optional<Refusal> refusalOf (std::string_view op, const Running& running);
// The refusal of this very Intent: hiding the Settings window or the Export sheet is never refused.
std::optional<Refusal> refusalOf (const Intent& intent, const Running& running);

// Whether the Error is a refusal by the running activity: one of its codes, with the field
// `gesture` (the control socket's `refused`).
bool isRefusal (const core::Error& error);

// Why a control is unavailable (its tooltip), from the code its op is refused with.
std::string unavailableReason (std::string_view code);
} // namespace overdub::ui
