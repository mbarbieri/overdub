#pragma once

#include <chrono>

namespace overdub::ui
{
// The macOS double-click speed (System Settings ▸ Mouse), which double-Space follows.
std::chrono::milliseconds systemDoubleClickInterval();
} // namespace overdub::ui
