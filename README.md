# MASHER

A "button masher": the input layer for Skyrim SKSE plugins, as a build-time C++23 library. MIT.

It reads every input event at the game's one input dispatch (the `SendEvent` call in
`BSInputDeviceManager::PollInputDevices`), before any sink (PlayerControls, menus, the camera) sees it, and gives a
plugin:

- **Queries**: `IsDown`, `Pressed`, `Released`, `HeldFor`, `Tapped`, `LastPress`, stick and mouse history. Real-time
  seconds, so slow time does not stretch a tap. Safe from any thread.
- **Taking input**: while the plugin's `wantsInput` says so, the game is handed no events and the plugin gets
  every press, release and typed character, so a pause-less overlay keeps the character still under a click.
- **The input context**: `GameplayOwnsInput()` / `InputContext()`, read from the engine's own context stack
  (`ControlMap::contextPriorityStack`). An unpaused menu from any mod counts as a menu, because every menu that maps
  input pushes its context. It does not use `GameIsPaused()` or a list of menus.
- **Takeovers**: `TakeOver(key, holdSeconds)` hides a button from the game while gameplay owns input. A quick
  release is replayed to the game as a tap; a hold is the plugin's alone. Use it for a modifier button that must
  still work as itself.

AE only (1.6.1170 pin). On SE and VR it initialises, hooks nothing, and every query answers its idle value.

## Use

```cmake
# after CommonLibSSE's target exists
FetchContent_Declare(MASHER
    GIT_REPOSITORY https://github.com/Cassieandstuff/libs-MASHER.git
    GIT_TAG        <commit>)
FetchContent_MakeAvailable(MASHER)
target_link_libraries(MyPlugin PRIVATE masher::masher)
```

`masher::masher` compiles against the consumer's CommonLibSSE target (`MASHER_COMMONLIB_TARGET`, default
`CommonLibSSE::CommonLibSSE`). Without that target only the game-free `masher::core` and its tests build.

```cpp
#include <masher/Masher.h>

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    masher::Init({ .name = "MyPlugin", .log = &MyLog });
    // ...
}
```

`Init` runs on the main thread, once, from `SKSEPluginLoad` or later. MASHER uses its own 64-byte trampoline, so
the plugin's `SKSE::AllocTrampoline` budget does not need to include it.

## Several plugins, one hook

Every plugin that links MASHER carries its own copy. They settle ownership in load order:

1. The first copy to `Init` claims a slot in a named file mapping that only this process can see
   (`Local\MASHER.Host.<pid>`). It owns the dispatch hook and publishes a `Host` (`API/masher/Abi.h`).
2. Every later copy finds that host in the slot and registers its `Client` with it instead of hooking.
3. A copy loaded alone owns the hook itself.

On each dispatch the owner asks every client whether it wants input. If any client does, the game gets no events
that frame; this is the one swallow decision. Then every client observes the frame's events, and the owner hands
the game the list minus any events a takeover hid, plus any replays. Each copy keeps its own buffer, takeovers and
taker, so a copy's behaviour comes from its own version of the code. Only the small `Abi.h` contract is shared.

The slot is used instead of SKSE messaging or a named export because every copy is alike. There is no plugin name to
message or to `GetModuleHandle`, and SKSE messages arrive only after every plugin has loaded. The slot settles
ownership during `SKSEPluginLoad` itself.

`Abi.h` is versioned. A copy refuses a host with a different major version, and a host refuses such a client. Both
log who owns the hook, both versions, and that the refused copy's input stays off. Minor versions only append
fields; every struct starts with its size.

## Why its own hook

The dispatch is a single `CALL rel32`. MASHER rewrites it with `write_call<5>` on its own trampoline instead of
using any one plugin's hook registry. A copy has to hook it from inside any plugin without that plugin's hook
library, and sharing between plugins is the host's job. `write_call` also chains with any other mod that rewrote
the same CALL, because their target becomes MASHER's original.

## Layout

| Path | What |
|---|---|
| `API/masher/Masher.h` | the API |
| `API/masher/Abi.h` | the contract between copies |
| `src/core/` | game-free: buffer, takeover machine, list hand-off, rendezvous (`masher::core`) |
| `src/game/Masher.cpp` | the CommonLibSSE side: hook, host, client |
| `tests/` | CTest suite over `src/core` |

Build the tests standalone with `cmake --preset dev`, `cmake --build --preset dev` and `ctest --preset dev`.
