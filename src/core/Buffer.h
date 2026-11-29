#pragma once

#include <masher/Masher.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

/// @file
/// @brief The query buffer, game-free: fed one dispatch at a time as Raw events, asked with an explicit clock.
/// @note  The seed is True Flight's InputBuffer (a ring of per-frame stick + button state, Skyrim Content Tools,
///        Cassieandstuff), shaped per physical key rather than per named action. Not locked: the caller holds one.

namespace masher::core {

    /// @brief One input event reduced to what the buffer reads.
    struct Raw {
        enum class Kind : std::uint8_t { Button, Stick, MouseMove };
        Kind          kind   = Kind::Button;
        Device        device = Device::Keyboard;
        std::uint32_t code   = 0;       ///< Button: id code
        bool          down   = false;   ///< Button: the press edge (value > 0, no held time yet)
        bool          up     = false;   ///< Button: the release edge (value 0 after being held)
        bool          right  = false;   ///< Stick: the right stick
        float         x = 0.0f, y = 0.0f;   ///< Stick: its position; MouseMove: its movement
    };

    class Buffer
    {
    public:
        /// @brief One dispatch's events (`count` may be 0: a frame the game got nothing), at real time `now`.
        void Record(const Raw* events, std::size_t count, double now);

        [[nodiscard]] std::uint64_t Frame() const { return m_frame; }
        [[nodiscard]] bool          IsDown(Key key) const;
        [[nodiscard]] bool          Pressed(Key key, std::uint32_t frames = 1) const;
        [[nodiscard]] bool          Released(Key key, std::uint32_t frames = 1) const;
        [[nodiscard]] float         HeldFor(Key key, double now) const;
        [[nodiscard]] bool          Tapped(Key key, float maxHold) const;
        [[nodiscard]] bool          LastPress(Key& key, std::uint64_t& frame) const;
        [[nodiscard]] Axis2         Stick(bool right, std::uint32_t framesAgo) const;
        [[nodiscard]] Axis2         Mouse(std::uint32_t framesAgo) const;

    private:
        /// @invariant `downFrame`/`upFrame` are Frame() stamps (0 = never); `downAt` is valid while `down`.
        struct KeyState {
            bool          down      = false;
            std::uint64_t downFrame = 0;
            std::uint64_t upFrame   = 0;
            double        downAt    = 0.0;
            float         lastHold  = 0.0f;   ///< seconds the last completed press lasted
        };

        struct Sample {
            Axis2 left, right, mouse;
        };

        static std::uint64_t Id(Key k) { return (static_cast<std::uint64_t>(k.device) << 32) | k.code; }
        [[nodiscard]] const KeyState* Find(Key k) const;
        [[nodiscard]] bool            Within(std::uint64_t stamp, std::uint32_t frames) const;
        [[nodiscard]] Sample          At(std::uint32_t framesAgo) const;

        std::uint64_t                               m_frame = 0;
        std::unordered_map<std::uint64_t, KeyState> m_keys;
        std::array<Sample, kHistory>                m_ring{};
        Axis2                                       m_left, m_right;   ///< sticks report only on change: held here
        Key                                         m_lastKey;
        std::uint64_t                               m_lastKeyFrame = 0;
    };

}  // namespace masher::core
