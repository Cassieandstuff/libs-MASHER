#pragma once

#include <cstdint>

namespace RE {
    class InputEvent;
}

/// @file
/// @brief The contract between MASHER copies in different plugins: the owner's Host, and the Client every copy
///        (the owner's included) registers with it. Plain structs of function pointers, so copies built by different
///        compilers and CommonLib versions still meet.
/// @note  Versioning: `kMajor` changes when a field changes meaning or moves; a copy refuses a host of another major
///        (logged) and the host refuses such a client. `kMinor` grows when fields are appended; each struct starts
///        with its `size`, so a reader takes a newer struct's prefix and leaves an older struct's missing tail unread.
///        `size`, `major` and `minor` lead both structs in every version, so any two copies can read each other's.
/// @note  Found through a process-local named file mapping (Rendezvous.h) that holds the owner's Host pointer.

namespace masher::abi {

    inline constexpr std::uint32_t kMajor = 1;
    inline constexpr std::uint32_t kMinor = 0;

    /// @return Whether a copy built against `major` can work with this build's structs.
    constexpr bool Compatible(std::uint32_t major) noexcept { return major == kMajor; }

    /// @brief Bits of Client::observe's `flags`.
    enum Flags : std::uint32_t {
        kSwallowed = 1u << 0,   ///< some client takes input this dispatch: the game is handed no events
        kWanted    = 1u << 1,   ///< this client's own wantsInput answered true this dispatch
    };

    /// @brief One copy, as the owner sees it. Every callback runs on the main thread, inside the dispatch, in the
    ///        order of one dispatch: every wantsInput, then every observe, then (unless swallowed) claims for each
    ///        event and injected, then the game's own dispatch, then every after.
    struct Client {
        std::uint32_t size  = sizeof(Client);
        std::uint32_t major = kMajor;
        std::uint32_t minor = kMinor;
        const char*   name  = "?";
        void*         ctx   = nullptr;

        /// @brief Whether this client takes input this dispatch. Null: never.
        bool (*wantsInput)(void* ctx) = nullptr;

        /// @brief The dispatch's events as the devices produced them (`events` may be null), before any filtering.
        void (*observe)(void* ctx, const RE::InputEvent* events, std::uint32_t flags) = nullptr;

        /// @brief Whether this client hides `event` from the game this dispatch. Null: never.
        bool (*claims)(void* ctx, const RE::InputEvent* event) = nullptr;

        /// @brief Writes up to `max` events this client hands the game after the dispatch's own; returns how many.
        /// @note  The events are the client's and must live until the next dispatch; the owner links them through
        ///        `next` for the one call. Null: never.
        std::uint32_t (*injected)(void* ctx, RE::InputEvent** out, std::uint32_t max) = nullptr;

        /// @brief After the game's sinks have seen the dispatch (swallowed or not). Null: nothing.
        void (*after)(void* ctx) = nullptr;
    };

    /// @brief The owner's side, published once and never freed.
    struct Host {
        std::uint32_t size  = sizeof(Host);
        std::uint32_t major = kMajor;
        std::uint32_t minor = kMinor;
        const char*   owner = "?";   ///< the owning plugin's name

        /// @brief Whether the dispatch is hooked.
        bool (*hooked)() = nullptr;

        /// @brief Registers `client` (kept by pointer: it must outlive the process). Main thread.
        /// @return false when the client's major is incompatible or the host is full.
        bool (*add)(const Client* client) = nullptr;
    };

}  // namespace masher::abi
