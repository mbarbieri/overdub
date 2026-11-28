#pragma once

#include "core/Error.h"
#include "song/Song.h"
#include "ui/Intent.h"

// Every Song setting outside history (intent::SongSetting) as one function from a Song to the
// changed Song, the way ui/SongEdits.h pairs each plain edit with its Song. The caller stores the
// result with OpenSong::changeSettings, never as an undo step. Every check on the Song lives here,
// because the same Intent arrives from a page and from the socket; whether the device offers the
// input channels is the caller's check (the Song cannot tell).
namespace overdub::ui
{
core::Expected<song::Song> withSongSetting (song::Song song, const intent::SongSetting& setting);

// Logs the setting once it changed the Song.
void logSongSettingSet (const intent::SongSetting& setting);
} // namespace overdub::ui
