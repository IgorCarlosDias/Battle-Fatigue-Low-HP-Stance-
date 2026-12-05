# Changelog

All notable changes to **Battle Fatigue (Low HP Stance)** are documented in this file.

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
