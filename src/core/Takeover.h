#pragma once

#include <masher/Masher.h>

#include <cstdint>

/// @file
/// @brief The tap-versus-hold takeover of one key, game-free: what to do with each of its button events.

namespace masher::core {

    struct Takeover {
        enum class Phase : std::uint8_t {
            Idle,      ///< up, or a press this takeover never saw start
            Taken,     ///< a press that started while gameplay owned input: hidden from the game
            Passing,   ///< a press that started elsewhere (a menu, an overlay): the game's, untouched
        };

        Key    key;
        float  hold      = 0.25f;   ///< seconds from which a press is the taker's alone
        Phase  phase     = Phase::Idle;
        double downAt    = 0.0;
        bool   pendingUp = false;   ///< a replayed tap's release still owed to the game
    };

    enum class Verdict : std::uint8_t {
        Pass,          ///< the game gets the event
        Claim,         ///< the event is hidden from the game
        ClaimReplay,   ///< hidden, and the game gets a press now and its release on the next frame it takes input
    };

    /// @brief One button event of `t.key`.
    /// @param down,up    the event's press and release edges (neither: a repeat of a held button)
    /// @param gameplay   whether gameplay owned input this dispatch
    /// @param swallowed  whether the game is handed nothing this dispatch (an overlay takes input)
    /// @note  A release in a swallowed dispatch replays nothing: the game is not taking input then.
    Verdict Step(Takeover& t, bool down, bool up, double now, bool gameplay, bool swallowed);

}  // namespace masher::core
