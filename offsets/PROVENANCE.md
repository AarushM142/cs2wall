# Where each file came from

| File | Source | Build | Status |
|---|---|---|---|
| `offsets.json` | github.com/Razrulz/cs2dumper (unofficial, pushed 2026-11-05) | unknown, newer than 14193 | **Verified live on game build 14196 on 2026-11-09** with `cs2wall --diagnose`: dwEntityList (heap pointer, 10 controllers matched designer name), dwLocalPlayerPawn (matched a verified pawn), dwViewMatrix (valid matrix, clip.w signs consistent with positions). Other RVAs in the file are unused by cs2wall and unverified. |
| `offsets.a2x-build14193.json` | github.com/a2x/cs2-dumper `output/offsets.json`, 2026-10-30 | 14193 | Stale on 14196 (dwEntityList pointed inside client.dll). Kept for reference only; not loaded. |
| `client_dll.json` | github.com/a2x/cs2-dumper `output/client_dll.json`, 2026-10-30 | 14193 | The schema fields cs2wall uses are identical to Razrulz's 2026-11-05 `client_dll.json`. Class field offsets verified live (names, health, team, origin, view offset, bones all read sane values). |
| `info.json` | hand-written | 14196 | Build gate: the reader refuses other builds unless started with `--ignore-build`. |
| `cs2_layout.json` | assumed layout constants; joint indices measured on 14196 | 14196 | Entity list layout verified by the designer-name check. Joint indices derived from bone positions of two living players (limb segment lengths 11-18 units, consistent across players). |

## Aim values (build 14196)

| Value | Kind | Source file | Status |
|---|---|---|---|
| `dwViewAngles` (client.dll + 0x2581098) | RVA | `offsets.json` (Razrulz) | **Verified live** with `--aim-probe` (tracks the mouse; agrees with `pawn.v_angle` while the local player is alive) and read cleanly by `--aim-status` on 2026-11-09. |
| `C_BasePlayerPawn.v_angle` (+0x13A8) | schema field | `client_dll.json` (a2x, build 14193 schema) | Verified live (same runs). |
| `C_CSPlayerPawn.m_bIsScoped` (+0x1EA0) | schema field | `client_dll.json` | Read by `--aim-status`; zoom behaviour seen in the sniper probe. |
| `m_entitySpottedState.m_bSpottedByMask` | schema field | `client_dll.json` | Bit-to-slot mapping confirmed; **timing vs line of sight UNVERIFIED**. "Visible only" stays locked until you set `aimGates.spottedTimingVerifiedBuild` in `cs2_layout.json` after `--aim-probe 30` (hold F9 only while an enemy is visible). |
| Aim-punch / view-punch fields | schema fields | `client_dll.json` | Snapshots at a base tick; the decay formula is **UNKNOWN**. Recoil compensation is locked off. |
| Mouse counts to degrees, input latency | measured | in-game calibration, stored in `config/esp_config.json` | **Not measured yet.** Whether CS2 accepts injected `SendInput` relative moves is **UNKNOWN** until the first calibration succeeds. |
| OS cursor hidden in-game | live reading | `GetCursorInfo` | **UNVERIFIED for CS2**: it read "hidden" while the game was not focused. The Aim tab shows the live value and the guard can be switched off. |

After a CS2 patch: run `cs2wall --diagnose`. If it fails, replace `offsets.json` (and `client_dll.json`) from a newer dump and update `info.json`.
