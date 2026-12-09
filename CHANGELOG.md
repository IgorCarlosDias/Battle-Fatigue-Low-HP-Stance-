# Changelog

All notable changes to **Battle Fatigue (Low HP Stance)** are documented in this file.

## [2.2.2] - 2026-12-08

### Fixed
- **Player 1 / Player 2 toggles now apply instantly:** Disabling a side in the overlay while that fighter was already exhausted kept the stance on until the battle ended. Config changes (overlay or `F7`) are now enforced on the very next frame.
- **Genuine stand-stuns are never cancelled:** The cleanup path only restores the locomotion cache when Battle Fatigue itself wrote it, so the game's own stand-stun reaction is no longer cleared (previously this could happen ~10x/second while the mod was turned **OFF**).
- **No leftover stance on battle/pawn transitions:** The override is restored before fighter state is dropped (battle end, KO, character swap), so the fake stun values can no longer leak into the game's locomotion state machine.
- **Disabling from the overlay restores the cache immediately**, matching the `F7` behaviour.
- **Correct UE 5.1 GC flags** in object validation (`Garbage`, `Unreachable`, `PendingKill`); objects being collected are now rejected and live async-loaded objects are no longer misreported as invalid.
- **Overlay GPU synchronization:** Added a DX12 fence so command allocators are never reset while still in flight (prevents possible `DEVICE_REMOVED` with frame generation or deep frame queues).
- **All controllers supported in the overlay** (XInput slots 1–4, not only slot 1), so menu input never leaks to the Pause buttons underneath.

### Changed
- **Safer after game updates:** The Pause-menu integration is enabled only when every UI signature matches exactly once (validated game build), and the hardcoded `SSMenuButton` vtable call is checked before use. On an unrecognized build it disables itself and logs the build ID instead of risking a crash — the stance and the `F6` overlay keep working.
- **Hotkeys (`F6` / `F7` / `F9`) only respond while the game window is focused.**
- **Lower overhead:** Reflection lookups compare FNames without heap allocations (faster boot and no hitch when opening Pause); removed an unused pass-through hook.
- **INI auto-save is debounced** and written off the input thread; settings shared between threads are now atomic.
- Unicode-correct window subclassing (`SetWindowLongPtrW`), no hook teardown under the loader lock at process exit, and no forced log writes during gameplay when `logDebug=0`.

---

## [2.2.1] - 2026-12-05

### Fixed
- **Pause Menu navigation across all battle modes:** Removed hardcoded Up/Down explicit navigation overrides between `Retry`, `Battle Fatigue`, and `Explanation of Controls` so UE5's native `VerticalBox` navigation steps cleanly through every visible button in exact order across Training, VS Battle, Episode Battle, Custom Battle, and Tournament modes (fixing the focus skip / loop on `Explanation of Controls` in normal battles).

---

## [2.2.0] - 2026-12-05

### Added
- **Native Pause Menu Integration (`Battle Fatigue` button):** Injects a fully focusable, selectable **`Battle Fatigue`** button directly into the in-battle Pause menu (`WBP_Pause_C`), highlighting in orange with D-Pad / Arrow keys / Mouse and opening our settings menu on confirm (`A` / `Enter` / Click).
- **Original Responsive In-Game Settings Overlay (DX12 + Dear ImGui):**
  - Clean *Sparking! ZERO*-inspired dark navy (`#0B101B`) / energy cyan (`#29B6F6`) / golden amber (`#FFB300`) aesthetic — works seamlessly in **Exclusive Fullscreen**, Borderless, and Windowed modes without minimizing the game.
  - **100% resolution-independent scaling** (`720p`, Steam Deck `800p`, `1080p`, `1440p`, `4K`, and Ultrawide `21:9`/`32:9` aspect-ratio guard) with crisp TrueType (`Segoe UI`) vector typography.
  - Minimalist pill tabs (`General` | `Fine Tuning`), modern ON/OFF toggle switches, `- / +` numeric steppers with progress bars, dynamic description card, and full Keyboard + Mouse + Gamepad (D-Pad & Left Stick) support.
  - Also toggleable anytime via **`F6`** (no conflict with BetterfightZ's `F8`), with full input isolation so navigating the overlay never triggers Pause buttons underneath.
  - Safe **`0.10 s` minimum clamp** on both `Idle Delay` and `Air & Landing Delay` to prevent animation flicker during rapid movement/combos.

---

## [2.1.0] - 2026-12-04

### Added
- **Exclusive In-Game Pause Menu:** A standalone dark-themed **Battle Fatigue** settings panel now appears automatically on the side of the screen whenever you press **Start / Pause** during a fight (and can also be toggled anytime with **`F8`**).
- **Live Settings & Auto-Save:** Adjust Mod ON/OFF, HP Threshold (`1,000`–`50,000 HP` + quick `10k` / `15k` / `20k` presets), Player 1 / Player 2 toggles, Mid-Air Stance, Idle/Air delays, F7 hotkey, or Reset Defaults — every change applies live and saves automatically to `BattleFatigue.ini`.
- **Zero DX12 Hooks:** Built as a lightweight native overlay that never hooks DirectX 12 or steals controller/keyboard focus from the game.

---

## [2.0.1] - 2026-12-04

### Fixed
- **Boot-order race condition with other `.asi` plugins:** Fixed an issue where `BattleFatigue.asi` could initialize before Unreal Engine finished linking `KoratCharacterLocomotionComponent`'s properties and functions (`hooks=0`), causing the mod not to activate when used alongside other `.asi` plugins (such as *Bigger Beams & Blasts*). The init thread now waits until `LocomotionStateCache` and `SetLocomotionParameterCache` are fully registered before installing hooks.

---

## [2.0.0] - 2026-12-02

### Changed
- **Rewritten as a standalone Native C++ `.asi` plugin (`BattleFatigue.asi`):** Completely removed the UE4SS and Lua dependency.
- **Direct `UFunction::Func` hooking:** Hooks `SetLocomotionParameterCache` and `UpdateLocomotionParameterCache` synchronously on the Game Thread with dynamic UE5.1 reflection and AOB scanning (measured `~12 µs/call` in-game).
- **INI configuration (`BattleFatigue.ini`):** All settings (`enabled`, `hpThreshold`, `groundOnly`, `enableHotkeys`, `enableDevHotkeys`, `profile`, `logDebug`) are now configured in `SparkingZERO\Binaries\Win64\plugins\BattleFatigue.ini`.
- **SteamOS / Steam Deck friendly:** Uses standard `dsound.dll` ASI loading instead of UE4SS.

---

## [1.1.0] - 2026-11-26

### Fixed
- **Eliminated `0xC0000264` UE4SS crash:** Removed non-existent `.Z` access on `FVector2D` (`InputVectorCache`) and removed background `LoopAsync` thread execution; all evaluation and hook overrides now run synchronously on the Game Thread.
- **Restored active hook execution (`SetLocomotionParameterCache` + `UpdateLocomotionParameterCache`):** Fixed `hookFiredCount = 0` / stance not activating after removing `LoopAsync`, while keeping 100% Game-Thread execution.
- **Per-spawn capability probing (`st.caps`):** Probed all 10 hot-path locomotion cache properties once per character spawn in `resolveFighterComponents` so missing properties are never read at 60Hz (and logged once when `logDebug = true`).
- **Mid-air hover compatibility (`MOVE_CUSTOM = 6`):** Accepted `MovementMode = 6` alongside `1` (Walking) and `5` (Flying) while keeping `MOVE_FALLING (3)` blocked.

### Added
- **`config.enableDevHotkeys = false`:** Separated developer hotkeys (`F8` hot-reload, `F9` diagnostic snapshot) from `config.enableHotkeys` (`F7` live toggle).
- **`config.profile = false`:** Optional `os.clock()` hook profiler reporting calls/sec and average microseconds per call in `F9` diagnostics.

---

## [1.0.1] - 2026-11-26

### Fixed
- **RT x2 descent ground-lock:** Prevented overriding `LocomotionStateCache` during descent/landing transitions (`actSFL`, `JumpStatusCache`, `DashUpDownStatusCache`) and added stabilization delays.
- **Ki charge / action recovery:** Removed stale `IsRequestResetStateMachineCache` check so the exhausted stance resumes after charging Ki or completing actions without requiring a jump.

### Known Issues (Resolved in 1.1.0)
- Reading `InputVectorCache.Z` on `FVector2D` inside the 60Hz hook triggered UE4SS property errors associated with `0xC0000264` crashes.

---

## [1.0.0] - 2026-11-26

### Added
- Initial release of **Battle Fatigue (Low HP Stance)** for *Dragon Ball: Sparking! ZERO*.
- Automatic visual-only exhausted/panting idle stance when any fighter reaches their last (red) health bar (`HP <= 10,000` or `fallbackRatio = 0.30`).
- Ground and mid-air idle stance support with immediate cancel on movement/action input.
- Best-effort auto-disable checks for online battles and replays.
- Live toggle (`F7`), hot-reload (`F8`), and diagnostic snapshot (`F9`) hotkeys.
