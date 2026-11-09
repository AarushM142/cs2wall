# Project: Aim Assist Module for cs2wall (PRD + AI build prompt)

Act as a senior C++ systems programmer and game-systems reverse engineer.
Extend the existing `cs2wall` repository (external, read-only CS2 ESP overlay) with an aim module that has two modes: **Soft (humanized)** and **Blatant**.
Work in the repo's own style (C++20, MSVC, x64, CMake, GLM, Dear ImGui, namespaces `cs2wall::*`, no monolithic files). Show only changed/new files.

## 0. Hard rules for you (the AI)

1. **No downloads without my permission.** Do not clone, `git clone`, `curl`, `Invoke-WebRequest`, `pip/npm/vcpkg install`, or fetch any archive/binary/submodule from any repo or site until you have told me the exact URL, why you need it, and I have answered yes. Reading public pages in the browser/WebFetch for research is allowed; saving code from them to disk is not.
2. **Scan before trust.** For any code I approve you to bring in, put it in its own new empty directory, never run or build it first, and review it as untrusted. Report findings before any use. Check for: network calls (sockets, WinHTTP, URLs, webhooks, Discord/Telegram tokens), `CreateProcess`/`ShellExecute`/`system`/PowerShell strings, base64/XOR-obfuscated blobs, embedded PE/shellcode, `LoadLibrary` of unknown DLLs, driver loading (`NtLoadDriver`, `.sys`), registry persistence, credential/browser-data/clipboard access, `VirtualAllocEx`/`WriteProcessMemory` into processes other than the game, self-updaters, precompiled `.lib/.dll/.exe` in the tree, suspicious CMake `execute_process`/`file(DOWNLOAD)`, and `.gitmodules` pointing elsewhere. Prefer reading for ideas and re-implementing myself over copying code. Respect each repo's license.
3. **No invented game data.** Never invent offsets, signatures, struct layouts, bone indices, cvar defaults or build compatibility. Each value must come from my files (`offsets/*.json`, cs2-dumper output), from the current repo, or be marked **UNKNOWN** and gated off with a recipe to find it. Keep "unset" distinguishable from a real zero.
4. **Honest status.** You can't run CS2 or my compiler. Never say "built", "tested", "works" or "undetected" unless I report it. No detection guarantee exists; say so as a one-line status, not a lecture.
5. **Scope limit.** Aim behaviour only: target selection, angle math, input generation, humanization, config, UI. Do **not** write anti-cheat bypass or evasion code (no kernel drivers, handle hijacking, process hiding, signature spoofing, input-driver spoofing). The "Soft" mode is *behavioural* humanization, nothing else.

## 1. Research phase (before coding; report, then wait for my approval)

1. Inspect the repo: `src/cs2/{Process,Offsets,Cs2Reader}`, `src/core/Entity.h`, `src/entities/*`, `src/math/WorldToScreen.*`, `src/config/Config.*`, `src/ui/MenuPanel.*`, `offsets/client_dll.json`, `CMakeLists.txt`. State what already exists (entity snapshots with origin, viewOffset, joints[], health, team, dormant, local flag; view-projection matrix; read-only `Process`; JSON config; ImGui menu) and what is missing.
2. Research public sources (read-only, via browser/search): well-known open CS2 external projects, cs2-dumper (a2x), UnknownCheats CS2 threads, Source 2 view-angle/aim-punch documentation, and general writing on humanized aim (Bezier/ease curves, reaction time, overshoot, micro-jitter, target switching delay, FOV-gated engagement). Cite every source URL you used. Do not download anything; summarize ideas in your own words.
3. Produce a **gap list** of every value the aim module needs that the repo does not have (see §3) and, for each, a concrete find-it recipe (string/xref, dumper field, ReClass check).
4. Produce the folder plan, data flow and implementation plan, then **stop and wait for my approval**.

## 2. Architecture (new modules)

- `src/aim/AimMath.{h,cpp}` – pure functions, unit-testable without the game: `calcAngles(eyePos, targetPos)` → pitch/yaw, angle delta with wrap/normalize to [-180,180], FOV distance (angular), clamp, world→mouse-counts conversion. State the coordinate system (Source 2: +X forward-ish world, Z up, right-handed; degrees) explicitly and the units of every function.
- `src/aim/TargetSelector.{h,cpp}` – picks a target from `EntityManager` snapshots: alive, not dormant, not local, enemy (respect `enemiesOnly`), valid joints; choose by smallest angular distance to the crosshair within the FOV; hysteresis so the target is not flipped every frame; configurable hitbox (Head/Neck/Chest/…), re-validated right before every input.
- `src/aim/Humanizer.{h,cpp}` – soft-mode motion shaping (see §4). Pure and seedable for tests.
- `src/aim/InputSender.{h,cpp}` – RAII wrapper over `SendInput` relative mouse movement with sub-count remainder accumulation; releases anything it holds on stop/focus loss. No memory writes in the game process.
- `src/aim/AimController.{h,cpp}` – state machine: Idle → Acquire → Track → Cooldown; runs on its own thread or the overlay tick, reading the latest `Frame` snapshot only.
- Config additions to `Config.{h,cpp}` + a new "Aim" tab in `MenuPanel`.
- Extend `Offsets` (via the existing JSON loader and its "list every missing name" error style) with the new values in §3. Each carries build number and kind (RVA / schema field offset).

## 3. Data the module needs (verify against my dump; mark UNKNOWN if absent)

| Need | Source in repo today | Status |
|---|---|---|
| Enemy bone/joint world positions | `EntitySnapshot::joints`, `jointBone` in `cs2_layout.json` | exists, bone indices are **ASSUMED** in the repo, must be confirmed in-game |
| Local eye position | local origin + `m_vecViewOffset` | derivable from existing snapshot |
| Local current view angles (pitch/yaw) | not read | **UNKNOWN**: look for `dwViewAngles` in `offsets.json` (cs2-dumper) or schema field on the local pawn/controller (candidate names: `m_angEyeAngles`, `v_angle`); confirm in ReClass by moving the mouse |
| Local aim punch (recoil) | not read | **UNKNOWN**: `C_CSPlayerPawn.m_aimPunchAngle` in `client_dll.json`; confirm value changes while firing |
| Mouse sensitivity and `m_yaw`/`m_pitch` for counts→degrees | not read | **UNKNOWN**: either read the cvars (find via convar list/string xref) or let the user calibrate in-menu; label as **uncalibrated** until measured |
| Visibility (target not behind a wall) | not read | **UNKNOWN**: e.g. spotted-by-mask style fields (`m_entitySpottedState`) from the dumper, or map-geometry raycast (large, optional); gate "visible only" until a verified source exists |
| Local weapon / is-firing / ammo (for optional trigger logic) | not read | **UNKNOWN**, optional, out of scope unless I ask |

Validate everything like the existing reader does: module range, `isUserPointer`, finite floats, pitch in [-89,89], yaw in [-180,180], absurd-coordinate rejection, build-number check, partial read = failure.

## 4. Modes

### Mode A: Soft (humanized, behaviour-level only)
Goal: the cursor motion should resemble a skilled human, not a machine. All parameters in config, defaults conservative, labelled uncalibrated.
- Small angular FOV (default ~3–6°), engage only while the activation key is held (default: mouse side button; configurable) and the crosshair is already close to the target.
- Smoothing: ease-in/ease-out or Bezier path, not linear lerp; speed scaled by remaining distance; max angular speed cap (deg/s).
- Reaction delay: randomized 120–250 ms (seeded RNG, configurable range) from target acquisition to first movement.
- Imperfection: randomized aim point offset inside the hitbox, small overshoot-and-correct, micro-jitter/tremor of sub-degree amplitude, occasional "miss" tolerance, per-target variation.
- Target switching: forced re-acquire delay, no instant flick between targets.
- No movement when the game window is not focused, when dead, when the menu is open, or when the target becomes invalid; release/cancel immediately on key release.
- Optional: recoil compensation using `m_aimPunchAngle` partial (e.g. 50–100%) once the offset is verified; otherwise disabled.
- Statistics: log (debug only) angular speed, time-to-target and path curvature to help me tune.

### Mode B: Blatant
- Large or full-screen FOV (configurable up to 180°), instant or near-instant snap (smoothing = 0 optional), hitbox priority list, optional auto-target-switch, optional "visible only" if §3 visibility source exists, optional recoil compensation 100%.
- Same safety rules (focus check, validity re-check, stop on key release). Still uses relative mouse input; no memory writes in this version.
- Explicitly separate config presets so switching Soft ↔ Blatant is one menu toggle plus a hotkey, and a panic key disables all aim output and clears state.

## 5. Config and UI

- JSON persistence via existing `Config`, new keys with clamped ranges; missing keys keep defaults.
- ImGui "Aim" tab: mode selector, activation key picker, FOV circle drawn by the overlay (reuse `EspRenderer`), hitbox choice, smoothing/reaction/jitter sliders (Soft), snap options (Blatant), sensitivity calibration helper, per-gap status indicators ("view angles: UNKNOWN – module disabled").
- Aim stays disabled and visibly flagged until every required §3 value is loaded and validated.

## 6. Engineering requirements

- Pure math separate from I/O; unit-test target (plain asserts or a tiny CTest executable) for `AimMath` and `Humanizer`.
- Thread-safe: aim thread reads the newest `Frame` copy; no shared mutable state without atomics/locks; bounded loops; no heap allocation per tick.
- Single cleanup path for init failure and shutdown; release input state in the destructor.
- Don't change existing ESP behaviour; keep the read-only `Process` as is unless a feature strictly requires otherwise and I approve it.

## 7. Delivery format

1. Research report (sources, security-scan results for anything I approved, gap list) → wait for approval.
2. Plan → wait for approval.
3. Implementation, module by module, each with exact build commands.
4. Closing status in four parts: files delivered; build status ("not built here, build with: …"); checks to run first (unit tests, offsets loader output); what must be verified in-game (view-angle read, sensitivity calibration, bone indices, visibility). Then exact missing inputs and the shortest next step.
