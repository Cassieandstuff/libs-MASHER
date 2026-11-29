#pragma once

/// @file
/// @brief How MASHER copies in different plugins find each other: a pointer slot in a named file mapping that only
///        this process can see. The first copy to fill it owns the dispatch; every later copy reads the owner from it.
/// @note  Why not SKSE messaging or a named export: every copy is alike, so there is no plugin name to message or to
///        GetModuleHandle, and messages arrive only after every plugin has loaded. The slot settles ownership during
///        SKSEPluginLoad itself, in load order, whichever plugins carry MASHER.
/// @note  The mapping's handle is kept open for the life of the process, so the slot outlives every reader.

namespace masher::core {

    /// @brief Claims `name`'s slot for `mine`, or finds who has it.
    /// @param name  the mapping's name (Process() for the real one; tests pass their own)
    /// @return The slot's pointer after the claim: `mine` when this caller owns it, the owner's otherwise, null when
    ///         the mapping could not be made (then the caller is alone and owns nothing shared).
    const void* Claim(const wchar_t* name, const void* mine);

    /// @return This process's slot name, `Local\MASHER.Host.<pid>`. The ABI major is deliberately not in it: copies of
    ///         every version meet in one slot, so an incompatible pair is refused instead of hooking twice.
    const wchar_t* Process();

}  // namespace masher::core
