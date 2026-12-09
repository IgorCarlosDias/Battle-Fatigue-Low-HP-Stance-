# Battle Fatigue (Low HP Stance) — Dragon Ball: Sparking! ZERO

[![Game](https://img.shields.io/badge/Game-Dragon%20Ball%3A%20Sparking!%20ZERO-orange)](https://github.com/IgorCarlosDias/Battle-Fatigue-Low-HP-Stance-)
[![Author](https://img.shields.io/badge/Author-Zayko96-blueviolet)](https://gamebanana.com/members/Zayko96)
[![Type](https://img.shields.io/badge/Plugin-Native%20C%2B%2B%20ASI%20(Zero%20UE4SS)-brightgreen)](https://github.com/IgorCarlosDias/Battle-Fatigue-Low-HP-Stance-/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

> **Created by:** **Zayko96**  
> Inspired by the classic **Budokai Tenkaichi 3** exhaustion mechanic.

---

### 📖 About the Mod / Sobre o Mod

**EN:**  
Inspired by **Budokai Tenkaichi 3**, where characters visibly showed severe exhaustion when their health was low. In *Sparking! ZERO*, fighters remain completely composed and relaxed even when they are 1 hit away from defeat.  
**Battle Fatigue** restores that classic BT3 immersion: whenever any fighter enters their **last (red) health bar (`HP <= 10,000`)**, their idle stance dynamically transitions to the panting/exhausted posture (**both on the ground and hovering in the air**).  
It is **100% visual only**, with **zero input delay, zero paralysis, and zero control lock**.

**PT-BR:**  
Inspirado no clássico **Budokai Tenkaichi 3**, onde os personagens ficavam visivelmente ofegantes e exaustos com pouca vida. No *Sparking! ZERO*, os lutadores mantêm a postura normal e relaxada mesmo estando a um golpe da derrota.  
O mod **Battle Fatigue** traz essa imersão de volta: quando qualquer lutador entra na **última barra de vida (vermelha / `HP <= 10.000`)**, a postura parada (*idle*) muda para a animação de cansaço/ofegante (**no chão e flutuando no ar**).  
É **100% visual**, sem delay nos comandos e sem travar o personagem.

---

## ⚡ Features / Recursos

- **BT3-Style Immersion:** Automatically triggers on the final health bar (`HP <= 10,000` / Red Bar).
- **Ground & Mid-Air Support:** Works seamlessly whether your character is grounded or floating mid-air.
- **100% Visual / Zero Input Delay:** Hooks the engine's visual animation cache (`KoratCharacterLocomotionComponent`). Moving, dashing, blocking, vanishes, counters, charging ki, or attacking immediately cancels the pose on the exact same frame.
- **Universal Compatibility:** Works across the base roster, DLCs, transformations, and custom modded characters (no `.pak` / `.utoc` asset conflicts).
- **Auto-disables online (best effort):** Attempts to disable itself automatically during online matches and replays.
- **Native C++ `.asi` Plugin (Zero UE4SS):** Standalone native plugin running synchronously on the Game Thread via direct `UFunction::Func` hooking (~12 µs/call measured in-game, zero UE4SS/Lua dependency).

---

## 📋 Requirements / Requisitos

- **Dragon Ball: Sparking! ZERO** (PC — Steam / Windows 64-bit, or SteamOS / Steam Deck)
- **Ultimate ASI Loader (`dsound.dll`)** in `SparkingZERO\Binaries\Win64\` *(already included if you use Unverum, UTOC Signature Bypass, or BetterfightZ)*.
- **No UE4SS required!**

---

## 🛠️ Installation / Instalação

1. Download the latest release (`Battle-Fatigue-Low-HP-Stance-v2.2.2.zip`).
2. Copy `BattleFatigue.asi` and `BattleFatigue.ini` into:
   ```text
   <GameDirectory>\SparkingZERO\Binaries\Win64\plugins\
   ```
   *(Or extract the `SparkingZERO` folder from the `.zip` directly into your game root directory.)*
3. Launch the game!

**Steam Deck / SteamOS:** Add `WINEDLLOVERRIDES="dsound=n,b" %command%` to Steam Launch Options.

---

## ⚙️ Configuration & In-Game Hotkeys

You can tweak settings in `SparkingZERO\Binaries\Win64\plugins\BattleFatigue.ini`:

| Setting | Default | Description |
| :--- | :--- | :--- |
| `enabled` | `1` | Enable or disable the mod |
| `hpThreshold` | `10000.0` | Health trigger threshold (`10000` = last red bar) |
| `fallbackRatio` | `0.30` | HP ratio used when a fighter's max HP is at or below `hpThreshold` |
| `enablePlayer1` | `1` | Apply to Player 1 |
| `enablePlayer2` | `1` | Apply to Player 2 / CPU |
| `groundOnly` | `0` | `0` = ground & air; `1` = ground only |
| `maxIdleSpeed` | `25.0` | Velocity threshold to consider idle |
| `maxInputMagnitude` | `0.05` | Analog stick deadzone (moving past it cancels the stance) |
| `idleDelaySec` | `0.10` | Wait after stopping before showing the stance (min `0.10`) |
| `airTransitionDelaySec` | `0.25` | Extra wait after jumps, landings and dash up/down (min `0.10`) |
| `enableHotkeys` | `1` | Enable live toggle hotkey (`F7`) |
| `enableDevHotkeys` | `0` | Enable diagnostic dump hotkey (`F9`) |
| `profile` | `0` | Measure hook calls/sec and average µs in `F9` dump |
| `logDebug` | `0` | Diagnostic log to `%TEMP%\BattleFatigueASI.log` |

### In-Game Menu & Hotkeys:
- **Pause (`Start`) → `Battle Fatigue`** — Opens the in-game settings overlay (changes apply live and auto-save to `BattleFatigue.ini`).
- **`F6`** — Toggle the Battle Fatigue settings overlay anytime.
- **`F7`** — Toggle Battle Fatigue ON / OFF live (`enableHotkeys=1`).
- **`F9`** — Dump live diagnostics & profiler stats to `%TEMP%\BattleFatigueASI.log` (requires `enableDevHotkeys=1`).

> Hotkeys only respond while the game window is focused. After a game update, if the Pause-menu button no longer appears, the mod has safely disabled that integration for the unrecognized build — the stance and the `F6` overlay keep working.

---

## 👤 Credits & Author

- **Author / Mod Creator:** **Zayko96**
- **Repository:** [GitHub - Battle-Fatigue-Low-HP-Stance-](https://github.com/IgorCarlosDias/Battle-Fatigue-Low-HP-Stance-)
- **Feedback & Bug Reports:** Please report any issues or suggestions on the GameBanana submission page or GitHub Issues!

---

## 📄 License

Released under the [MIT License](LICENSE).
