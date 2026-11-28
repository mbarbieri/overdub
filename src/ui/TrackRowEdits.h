#pragma once

#include "song/Song.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// What a Record mode Track row offers, as pure functions the row Components call: its input
// picker's choices, the number of the Pass it records into and its menu. Arming and picking an
// input are Song settings outside history (ui/SongSettings.h).
namespace overdub::ui
{
// One entry of a Track row's input picker: the device input channels it records (0-based) and
// its label. Empty channels = "No input".
struct InputChoice
{
    std::vector<int> channels;
    std::string label;

    bool operator== (const InputChoice&) const = default;
};

// "No input", then one mono choice per device input channel (labelled with its name), then one
// stereo choice per consecutive pair 1+2, 3+4, ... ("In 1 + In 2"). An odd last channel has no pair.
std::vector<InputChoice> inputChoices (const std::vector<std::string>& inputChannelNames);

// The index of the choice recording exactly these channels; nullopt when none does (a channel
// this device does not have, or a pair that is not offered).
std::optional<std::size_t> choiceIndexFor (const std::vector<InputChoice>& choices, const std::vector<int>& channels);

// One item of a Track row's menu.
enum class TrackMenuAction
{
    separate
};

struct TrackMenuItem
{
    TrackMenuAction action = TrackMenuAction::separate;
    std::string label;
    bool enabled = false;
    std::string tooltip; // why a disabled item is disabled; empty when enabled

    bool operator== (const TrackMenuItem&) const = default;
};

// What runs in the open Song that a Track's menu depends on.
struct TrackMenuState
{
    // The code start_separation is refused with now (ui/Availability.h), none when it may run.
    std::optional<std::string> separationRefusal;
};

// A Track's menu: "Separate...", enabled when the Track's Clips all play one Backing Track
// (song::separableBackingTrack) and start_separation may run. Disabled, its tooltip says why.
std::vector<TrackMenuItem> trackMenuFor (const song::Song& song, const song::Id& trackId, TrackMenuState state);

// The number the next Pass gets: one more than the Song's Passes ("Record Pass <n>").
int nextPassNumber (const song::Song& song);
} // namespace overdub::ui
