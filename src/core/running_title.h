// Licensed under GPLv2 or any later version
#pragma once

#include <atomic>
#include "common/common_types.h"

namespace Core {
// UI callbacks must not borrow the loader while the emulation thread can destroy it.
// Published once the loader knows the ID, including after a guest reset or title jump.
inline std::atomic<u64> running_title_id{};
} // namespace Core
