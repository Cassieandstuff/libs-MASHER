#include "core/Takeover.h"

namespace masher::core {

    Verdict Step(Takeover& t, bool down, bool up, double now, bool gameplay, bool swallowed)
    {
        using P = Takeover::Phase;
        if (down) {
            if (t.phase == P::Taken) return Verdict::Claim;
            if (gameplay && !swallowed) {
                t.phase  = P::Taken;
                t.downAt = now;
                return Verdict::Claim;
            }
            t.phase = P::Passing;
            return Verdict::Pass;
        }
        if (up) {
            const P was = t.phase;
            t.phase     = P::Idle;
            if (was != P::Taken) return Verdict::Pass;
            if (swallowed || now - t.downAt >= t.hold) return Verdict::Claim;
            t.pendingUp = true;
            return Verdict::ClaimReplay;
        }
        return t.phase == P::Taken ? Verdict::Claim : Verdict::Pass;
    }

}  // namespace masher::core
