# MASHER — working notes

The shared input layer for Skyrim SKSE plugins (README.md has the design). Extracted from Community Behaviors'
Advanced Input buffer and UI-host input (all the user's own code, relicensed from GPL-3 to MIT here). Consumers:
Community Behaviors and the quick-slot HUD plugin.

## Rules

- Public surface: `masher::masher`, `<masher/Masher.h>`. `<masher/Abi.h>` is the contract between copies in
  different plugins. Changing a field's meaning or position bumps `abi::kMajor`; appending one bumps `abi::kMinor`.
  `size`, `major` and `minor` lead both structs forever.
- `src/core/` stays game-free and tested (`tests/masher_test.cpp`). Game types live only in `src/game/`.
- CB must behave exactly as it did before the extraction: the swallow decision, the empty frame a swallowed
  dispatch records, the untouched list when nothing is hidden, and the buffer's semantics.
- AE only. The dispatch pin (`68617 + 0x7b`, 1.6.1170) matches CB's engine registry row
  `PollInputDevices_DispatchCall`.
- Never set `CMAKE_MSVC_RUNTIME_LIBRARY`; it inherits from the consumer.
- Comments are Doxygen annotations only (`///`), for the why, the contract or the gotcha. Never change the case of
  names.
