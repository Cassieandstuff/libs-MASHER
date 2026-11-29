#pragma once

#include <cstdint>

/// @file
/// @brief MASHER: a Skyrim SKSE plugin's view of the game's input, read at the game's one input dispatch, before any
///        sink (PlayerControls, menus, the camera) sees an event.
/// @note  Every plugin that links MASHER carries its own copy. The first copy to Init owns the dispatch hook and
///        publishes a versioned host (Abi.h); every later copy registers with it instead of hooking again. So there is
///        exactly one hook and one swallow decision however many plugins link MASHER, and each copy keeps its own
///        buffer, its own takeovers and its own taker. A copy alone owns the hook itself.
/// @note  AE only: the dispatch is pinned for AE (1.6.1170). On SE and VR Init succeeds, nothing is hooked, every query
///        answers its idle value and Hooked() is false.
/// @note  Thread-safe: the dispatch runs on the main thread; the queries may be called from any thread. Times are real
///        seconds (steady clock), not game time: a hold or a tap is the player's, unaffected by slow time.

namespace masher {

    /// @brief The device an event came from; values match RE::INPUT_DEVICE.
    enum class Device : std::uint8_t { Keyboard = 0, Mouse = 1, Gamepad = 2, VirtualKeyboard = 3 };

    /// @brief One physical button: its device and the device's own id code (DirectInput scan code, mouse button,
    ///        XInput button mask), as RE::ButtonEvent::GetIDCode gives it.
    struct Key {
        Device        device = Device::Keyboard;
        std::uint32_t code   = 0;
    };

    /// @brief A stick or the mouse over one frame.
    struct Axis2 {
        float x = 0.0f, y = 0.0f;
    };

    /// @brief One event handed to this copy's taker while it takes input from the game.
    /// @note  Buttons are presses and releases only (the repeats of a held button are left out) and only events that
    ///        carry an id code; `code` is the id code. A Char is a typed character; `code` is its code point.
    struct Event {
        enum class Kind : std::uint8_t { Button, Char };
        Kind          kind   = Kind::Button;
        Device        device = Device::Keyboard;
        std::uint32_t code   = 0;
        bool          down   = false;   ///< Button: pressed (true) or released (false); Char: always true
    };

    enum class LogLevel : std::uint8_t { Info, Warn, Error };

    /// @brief What one copy wants from the input layer. Every callback runs on the main thread.
    struct Options {
        /// @brief This plugin's name: in this copy's log lines and, when it owns the hook, in every other copy's.
        /// @pre   Outlives the process (a string literal).
        const char* name = "?";

        /// @brief Where this copy's log lines go; null drops them.
        void (*log)(LogLevel level, const char* message) = nullptr;

        /// @brief Whether this copy keeps the query buffer (Frame, IsDown, Stick...). Off: they answer idle values.
        bool buffer = true;

        /// @brief Asked once per dispatch: while any copy's answers true the game is handed no events at all, which is
        ///        how a pause-less overlay keeps the character from walking under a click.
        /// @note  Null: this copy never takes input.
        bool (*wantsInput)() = nullptr;

        /// @brief Each event of a dispatch this copy's wantsInput took, in order.
        void (*taken)(const Event& event) = nullptr;

        /// @brief Once per dispatch, after the game's sinks (PlayerControls, menus, the camera) have seen its events,
        ///        swallowed or not: where this frame's move input (PlayerControls::moveInputVec) is first complete.
        void (*afterDispatch)() = nullptr;
    };

    /// @brief What this copy is to the input layer.
    enum class Role : std::uint8_t {
        None,         ///< Init not called (or failed): every query answers its idle value
        Owner,        ///< this copy owns the dispatch hook (whether or not it attached: Hooked says)
        Subscriber,   ///< another plugin's copy owns the hook and this one is registered with it
        Refused,      ///< the owner carries an incompatible MASHER (logged): this copy stays idle
    };

    /// @brief Joins the input layer: owns the dispatch hook if no other copy does, else registers with the owner.
    /// @pre   Main thread, once, from SKSEPluginLoad or later (after SKSE::Init). `options` is copied.
    /// @return false when this copy stays idle: called twice, refused by an incompatible owner, or the owner is full.
    bool Init(const Options& options);

    /// @return This copy's role.
    Role GetRole();

    /// @return Whether the dispatch is hooked: whether events reach this copy and a wish for input can be granted.
    bool Hooked();

    /// @return The name of the plugin whose copy owns the hook; empty before Init.
    const char* OwnerName();

    /// @return How many dispatches this copy has seen (one per game frame, counted with or without the buffer).
    /// @note   One that stands still while a prompt waits means the game is not pumping input and nobody can answer it.
    std::uint64_t Dispatches();

    /// @brief The buffer's frame: one per dispatch. 0 before the first, and always without the buffer.
    std::uint64_t Frame();

    /// @brief Whether `key` is held now.
    bool IsDown(Key key);

    /// @brief Whether `key` went down within the last `frames` dispatches (1 = this frame).
    bool Pressed(Key key, std::uint32_t frames = 1);

    /// @brief Whether `key` came up within the last `frames` dispatches (1 = this frame).
    bool Released(Key key, std::uint32_t frames = 1);

    /// @brief Seconds `key` has been held; 0 while up.
    float HeldFor(Key key);

    /// @brief Whether `key` came up this frame after being held at most `maxHold` seconds.
    bool Tapped(Key key, float maxHold = 0.2f);

    /// @brief The latest key pressed on any device and the Frame() it went down on; false before any press.
    /// @note  For binding a key in a config page: compare `frame` with the Frame() the capture started at.
    bool LastPress(Key& key, std::uint64_t& frame);

    /// @brief The left (`right` false) or right stick, `framesAgo` dispatches back (0 = now), up to kHistory - 1.
    Axis2 Stick(bool right, std::uint32_t framesAgo = 0);

    /// @brief The mouse movement summed over one dispatch, `framesAgo` back (0 = now), up to kHistory - 1.
    Axis2 Mouse(std::uint32_t framesAgo = 0);

    /// @brief How many frames of stick and mouse history the buffer keeps.
    inline constexpr std::uint32_t kHistory = 32;

    /// @brief InputContext()'s answer when the engine's context stack is empty or not there yet.
    inline constexpr std::uint32_t kNoContext = 0xFFFFFFFFu;

    /// @return The engine's current input context: the top of ControlMap's context priority stack, an
    ///         RE::UserEvents::INPUT_CONTEXT_ID value (0 = gameplay), as it stood at the last dispatch.
    /// @note   Before the first dispatch (or unhooked) it reads ControlMap now: main thread only then.
    std::uint32_t InputContext();

    /// @return Whether gameplay owns input: the top input context is gameplay and no text field takes typing.
    /// @note   From the engine's own context stack, not from GameIsPaused or a list of menus: every menu that maps
    ///         input pushes its context, paused or not, so an unpaused menu from any mod counts, and a HUD-only menu
    ///         (no context of its own) does not.
    bool GameplayOwnsInput();

    /// @brief A takeover's handle; 0 is none.
    using TakeoverId = std::uint32_t;

    /// @brief Takes `key` from the game while gameplay owns input, for a modifier that must still work as itself.
    /// @note  A press that starts while GameplayOwnsInput() is hidden from the game until it is released. Released
    ///        before `holdSeconds`, the game is handed the tap after all (a press that frame, its release the next);
    ///        held longer, the press was this plugin's alone. A press that starts in a menu passes to the game
    ///        untouched. The buffer still sees the key either way: read it with IsDown / HeldFor / Tapped.
    /// @note  Several copies may take the same key: the game sees it if none of them hides it, and gets one replay
    ///        per copy that replays it.
    /// @return The takeover, or 0 when this copy is not hooked.
    TakeoverId TakeOver(Key key, float holdSeconds = 0.25f);

    /// @brief Ends a takeover. A replayed release still owed to the game is still handed to it.
    void Release(TakeoverId id);

}  // namespace masher
