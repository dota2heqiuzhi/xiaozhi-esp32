#include <cassert>

#include "device_state_machine.h"
#include "voice_interaction.h"

using voice_interaction::ResumeAfterReply;
using voice_interaction::ReturnToIdleAfterChannelClose;
using voice_interaction::SendCapturedAudio;
using voice_interaction::kButtonOnly;

int main() {
    assert(!ResumeAfterReply(true, false));
    assert(!ResumeAfterReply(false, true));
    assert(ResumeAfterReply(false, false) == !kButtonOnly);
    assert(SendCapturedAudio(true));
    assert(SendCapturedAudio(false) == !kButtonOnly);
    assert(ReturnToIdleAfterChannelClose(false, false));
    assert(!ReturnToIdleAfterChannelClose(true, false));
    assert(!ReturnToIdleAfterChannelClose(true, true));
    assert(ReturnToIdleAfterChannelClose(false, true) == !kButtonOnly);

    DeviceStateMachine states;
    assert(states.TransitionTo(kDeviceStateStarting));
    assert(states.TransitionTo(kDeviceStateActivating));
    assert(states.TransitionTo(kDeviceStateIdle));
    assert(states.TransitionTo(kDeviceStateConnecting));
    assert(states.TransitionTo(kDeviceStateListening));
    assert(states.TransitionTo(kDeviceStateIdle));  // The button ends capture.
    assert(states.TransitionTo(kDeviceStateSpeaking));  // The recorded turn replies.
    const auto next = ResumeAfterReply(false, false) ? kDeviceStateListening : kDeviceStateIdle;
    assert(states.TransitionTo(next));
    assert((states.GetState() == kDeviceStateIdle) == kButtonOnly);
    if (kButtonOnly) {
        assert(!SendCapturedAudio(states.GetState() == kDeviceStateListening));
        assert(states.TransitionTo(kDeviceStateListening));  // The next button opens capture.
        assert(SendCapturedAudio(states.GetState() == kDeviceStateListening));

        assert(states.TransitionTo(kDeviceStateIdle));  // Stop with a reply still pending.
        assert(states.TransitionTo(kDeviceStateConnecting));  // Reopen before it replies.
        // The old channel's close notification runs before the new open task.
        if (ReturnToIdleAfterChannelClose(false, states.GetState() == kDeviceStateConnecting)) {
            assert(states.TransitionTo(kDeviceStateIdle));
        }
        assert(states.GetState() == kDeviceStateConnecting);
        assert(states.TransitionTo(kDeviceStateListening));
    }
}
