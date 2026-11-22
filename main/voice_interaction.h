#pragma once

#include "sdkconfig.h"

namespace voice_interaction {

#ifdef CONFIG_BOARD_TYPE_BOILON_V2
inline constexpr bool kButtonOnly = true;
#else
inline constexpr bool kButtonOnly = false;
#endif

constexpr bool ResumeAfterReply(bool single_turn, bool manual_stop) {
    return !kButtonOnly && !single_turn && !manual_stop;
}

constexpr bool SendCapturedAudio(bool listening) {
    return !kButtonOnly || listening;
}

constexpr bool ReturnToIdleAfterChannelClose(bool channel_open, bool connecting) {
    // A new button turn owns the Connecting state while the old channel closes.
    return !channel_open && !(kButtonOnly && connecting);
}

}  // namespace voice_interaction
