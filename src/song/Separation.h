#pragma once

#include "core/Error.h"
#include "song/Song.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

// The Song change of a Separation (ADR 0007) as pure functions. A Separation splits the one Backing
// Track a Track's Clips come from into six new Backing Tracks, each on its own new Track right below
// the source Track. SongPackage::addSeparation writes the parts' files and makes the change one undo
// step; song/SeparationRun.h drives the helper.
namespace overdub::song
{
// One part the helper writes: its file stem in the helper's output folder ("bass" -> bass.wav)
// and the name of the Track it lands on, stored in the Song as UTF-8. The emoji are written as
// UTF-8 byte escapes so the source file's encoding cannot change them.
struct SeparationPart
{
    std::string_view fileStem;
    std::string_view trackName;
};

// The six parts in the helper's order (the model's `sources`), which is also the order of the new
// Tracks below the source Track.
inline constexpr std::array<SeparationPart, 6> separationParts { {
    { "bass", "\xf0\x9f\x8e\xbb Bass" }, // U+1F3BB violin
    { "drums", "\xf0\x9f\xa5\x81 Drums" }, // U+1F941 drum
    { "other", "\xf0\x9f\x8e\xb6 Other" }, // U+1F3B6 multiple musical notes
    { "vocals", "\xf0\x9f\x8e\xa4 Vocals" }, // U+1F3A4 microphone
    { "guitar", "\xf0\x9f\x8e\xb8 Guitar" }, // U+1F3B8 guitar
    { "piano", "\xf0\x9f\x8e\xb9 Piano" }, // U+1F3B9 musical keyboard
} };

// The Backing Track a Track can be separated from: the one every Clip of the Track plays.
// Errors: song.track_not_found (track_id), song.track_not_separable (track_id, reason: "no_clips"
// when the Track has no Clip, "take_clips" when a Clip plays a Take, "several_backing_tracks" when
// the Clips play different Backing Tracks, "backing_track_missing" when the Song lacks it).
core::Expected<Id> separableBackingTrack (const Song& song, const Id& trackId);

// The Song with the Separation applied: `parts` (one Backing Track per separationParts entry, in
// that order) added, each on a new Track below the source Track holding a copy of every source
// Track Clip that plays the part; the source Track muted and otherwise unchanged.
// Errors: separableBackingTrack's, song.separation_parts_invalid (expected, found: not one
// Backing Track per part).
core::Expected<Song> withSeparation (Song song, const Id& sourceTrackId, const std::vector<BackingTrack>& parts, const PickIndex& pickColour);

// The undo step label of a Separation: "Separate <original filename>" of the source Backing Track.
std::string separationStepLabel (const BackingTrack& source);
} // namespace overdub::song
