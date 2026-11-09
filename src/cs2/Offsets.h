#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/Entity.h"

namespace cs2wall::cs2 {

// Every build-dependent value the reader uses. Loaded at startup from the folder holding
// the cs2-dumper output (info.json, offsets.json, client_dll.json) plus cs2_layout.json.
// After a successful load nothing is "unset": loadOffsets() fails with a list of the missing
// names instead, so a zero here is a real zero from the files.
// Aim-module candidates. Every field comes from the dump files but NONE is verified yet: they are
// optional so "not present in the dump" stays distinguishable from a real zero. Used by --aim-probe.
struct AimCandidates {
  std::optional<std::uint64_t> client_dwViewAngles;      // offsets.json RVA
  std::optional<std::uint64_t> client_dwCSGOInput;       // offsets.json RVA
  std::optional<std::uint32_t> pawn_v_angle;             // C_BasePlayerPawn.v_angle (QAngle)
  std::optional<std::uint32_t> pawn_m_angEyeAngles;      // C_CSPlayerPawn.m_angEyeAngles (QAngle)
  std::optional<std::uint32_t> pawn_m_pAimPunchServices; // C_CSPlayerPawn pointer
  std::optional<std::uint32_t> pawn_m_pCameraServices;   // C_BasePlayerPawn pointer
  std::optional<std::uint32_t> pawn_m_flFOVSensitivityAdjust;  // float
  std::optional<std::uint32_t> pawn_m_bIsScoped;         // bool
  std::optional<std::uint32_t> pawn_m_entitySpottedState;  // EntitySpottedState_t
  std::optional<std::uint32_t> spotted_m_bSpotted;       // bool, inside EntitySpottedState_t
  std::optional<std::uint32_t> spotted_m_bSpottedByMask; // uint32[2], inside EntitySpottedState_t
  std::optional<std::uint32_t> aimPunch_predictableBaseAngle;     // QAngle
  std::optional<std::uint32_t> aimPunch_predictableBaseAngleVel;  // QAngle
  std::optional<std::uint32_t> aimPunch_unpredictableBaseAngle;   // QAngle
  std::optional<std::uint32_t> camera_m_vecCsViewPunchAngle;      // QAngle
  std::optional<std::uint32_t> scene_m_angAbsRotation;            // CGameSceneNode, QAngle
  std::optional<std::uint32_t> aimPunch_predictableBaseTick;      // int32 (GameTick_t)
  std::optional<std::uint32_t> aimPunch_predictableBaseTickInterpAmount;  // float
  std::optional<std::uint32_t> cameraBase_m_iFOV;                 // CCSPlayerBase_CameraServices, uint32
  std::optional<std::uint64_t> engine2_dwNetworkGameClient;       // offsets.json engine2.dll RVA
  std::optional<std::uint32_t> netClient_clientTickCount;         // offsets.json field inside it, int32
  std::optional<std::uint32_t> netClient_localPlayer;             // offsets.json field inside it, int32
};

struct Offsets {
  // --- info.json: the build the dump was made for ---
  std::int32_t buildNumber = 0;

  // --- offsets.json: RVAs relative to the module base ---
  std::uint64_t client_dwEntityList = 0;       // client.dll, pointer to CGameEntitySystem
  std::uint64_t client_dwLocalPlayerPawn = 0;  // client.dll, pointer to the local C_CSPlayerPawn
  std::uint64_t client_dwViewMatrix = 0;       // client.dll, 4x4 float view-projection
  std::uint64_t engine2_dwBuildNumber = 0;     // engine2.dll, int32 build number

  // --- client_dll.json: schema field offsets inside the class instance ---
  std::uint32_t CBasePlayerController_m_hPawn = 0;         // unused when m_hPlayerPawn exists
  std::uint32_t CCSPlayerController_m_hPlayerPawn = 0;     // CHandle to the pawn
  std::uint32_t CBasePlayerController_m_iszPlayerName = 0; // char[128] inline
  std::uint32_t C_BaseEntity_m_iHealth = 0;
  std::uint32_t C_BaseEntity_m_iTeamNum = 0;
  std::uint32_t C_BaseEntity_m_lifeState = 0;
  std::uint32_t C_BaseEntity_m_pGameSceneNode = 0;
  std::uint32_t C_BaseModelEntity_m_vecViewOffset = 0;
  std::uint32_t CGameSceneNode_m_vecAbsOrigin = 0;
  std::uint32_t CGameSceneNode_m_bDormant = 0;
  std::uint32_t CSkeletonInstance_m_modelState = 0;
  std::uint32_t CEntityInstance_m_pEntity = 0;            // -> CEntityIdentity
  std::uint32_t CEntityIdentity_m_designerName = 0;       // const char* inside the identity

  // --- cs2_layout.json: ASSUMED, not in the dump ---
  std::uint32_t viewOffsetVec3OffsetInField = 0;
  std::uint32_t identityInstancePtrOffset = 0;
  std::uint32_t entityListFirstChunkPtrOffset = 0;
  std::uint32_t entityListChunkShift = 0;
  std::uint32_t entityStride = 0;
  std::uint32_t handleIndexMask = 0;
  std::string controllerDesignerName;
  std::uint32_t boneArrayOffsetInModelState = 0;
  std::uint32_t boneStride = 0;
  std::array<std::uint32_t, kJointCount> jointBone{};
  std::uint32_t maxJointBone = 0;  // highest entry of jointBone

  AimCandidates aim;  // best-effort; never makes loadOffsets fail

  // cs2_layout.json aimGates.spottedTimingVerifiedBuild: the build for which the user confirmed (with
  // `--aim-probe`, holding the key only while an enemy was visible) that the spotted mask follows line
  // of sight closely enough to gate aim on it. 0 = not verified; a real build number is never 0.
  std::int32_t aimSpottedTimingVerifiedBuild = 0;
};

// Reads all four files from `dir`. On failure returns false and `error` lists every problem.
bool loadOffsets(const std::filesystem::path& dir, Offsets& out, std::string& error);

// Aim readiness, derived from what was loaded. Names are what the Aim tab shows next to a red gate.
// Empty result = nothing missing. The aim module stays disabled while aimMissingRequired() is non-empty.
std::vector<std::string> aimMissingRequired(const Offsets& o);
// Extra values the "visible only" option needs on top of the required ones.
std::vector<std::string> aimMissingForVisibleOnly(const Offsets& o);
// True only when the user-set verification build equals the loaded build.
bool aimSpottedTimingVerified(const Offsets& o);

}  // namespace cs2wall::cs2
