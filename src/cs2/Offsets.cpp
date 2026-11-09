#include "cs2/Offsets.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#include <nlohmann/json.hpp>

namespace cs2wall {

const char* jointName(Joint j) {
  static const char* const names[kJointCount] = {
      "Head",      "Neck",   "Chest",    "Spine", "Pelvis", "ShoulderL", "ElbowL", "HandL", "ShoulderR",
      "ElbowR",    "HandR",  "HipL",     "KneeL", "FootL",  "HipR",      "KneeR",  "FootR"};
  const int i = static_cast<int>(j);
  return (i >= 0 && i < kJointCount) ? names[i] : "?";
}

}  // namespace cs2wall

namespace cs2wall::cs2 {

namespace {
using json = nlohmann::json;

bool readJson(const std::filesystem::path& p, json& out, std::string& error) {
  std::ifstream f(p, std::ios::binary);
  if (!f) {
    error += "cannot open " + p.string() + "\n";
    return false;
  }
  out = json::parse(f, nullptr, /*allow_exceptions=*/false);
  if (out.is_discarded()) {
    error += "invalid JSON in " + p.string() + "\n";
    return false;
  }
  return true;
}

// Looks up a non-negative integer; records the path in `error` if absent or wrong type.
template <class T>
void need(const json* node, const char* key, const char* what, T& dst, std::string& error) {
  if (node && node->is_object()) {
    auto it = node->find(key);
    if (it != node->end() && it->is_number_unsigned()) {
      dst = static_cast<T>(it->get<std::uint64_t>());
      return;
    }
  }
  error += std::string("missing/invalid: ") + what + "\n";
}

const json* child(const json* node, const char* key) {
  if (!node || !node->is_object()) return nullptr;
  auto it = node->find(key);
  return it == node->end() ? nullptr : &*it;
}

// Optional lookups (aim candidates): absent or wrong type leaves the optional empty.
template <class T>
void optNumber(const json* node, const char* key, std::optional<T>& dst) {
  if (!node || !node->is_object()) return;
  auto it = node->find(key);
  if (it != node->end() && it->is_number_unsigned()) dst = static_cast<T>(it->get<std::uint64_t>());
}

void optionalField(const json* classes, const char* cls, const char* field, std::optional<std::uint32_t>& dst) {
  optNumber(child(child(classes, cls), "fields"), field, dst);
}

// client_dll.json -> client.dll.classes.<cls>.fields.<field>
void needField(const json* classes, const char* cls, const char* field, std::uint32_t& dst,
               std::string& error) {
  const json* fields = child(child(classes, cls), "fields");
  const std::string what = std::string("client_dll.json ") + cls + "." + field;
  need(fields, field, what.c_str(), dst, error);
}
}  // namespace

bool loadOffsets(const std::filesystem::path& dir, Offsets& o, std::string& error) {
  error.clear();
  json info, offs, schema, layout;
  const bool ok = readJson(dir / "info.json", info, error) & readJson(dir / "offsets.json", offs, error) &
                  readJson(dir / "client_dll.json", schema, error) &
                  readJson(dir / "cs2_layout.json", layout, error);
  if (!ok) return false;

  need(&info, "build_number", "info.json build_number", o.buildNumber, error);

  const json* client = child(&offs, "client.dll");
  const json* engine = child(&offs, "engine2.dll");
  need(client, "dwEntityList", "offsets.json client.dll.dwEntityList", o.client_dwEntityList, error);
  need(client, "dwLocalPlayerPawn", "offsets.json client.dll.dwLocalPlayerPawn", o.client_dwLocalPlayerPawn, error);
  need(client, "dwViewMatrix", "offsets.json client.dll.dwViewMatrix", o.client_dwViewMatrix, error);
  need(engine, "dwBuildNumber", "offsets.json engine2.dll.dwBuildNumber", o.engine2_dwBuildNumber, error);

  const json* classes = child(child(&schema, "client.dll"), "classes");
  needField(classes, "CBasePlayerController", "m_hPawn", o.CBasePlayerController_m_hPawn, error);
  needField(classes, "CCSPlayerController", "m_hPlayerPawn", o.CCSPlayerController_m_hPlayerPawn, error);
  needField(classes, "CBasePlayerController", "m_iszPlayerName", o.CBasePlayerController_m_iszPlayerName, error);
  needField(classes, "C_BaseEntity", "m_iHealth", o.C_BaseEntity_m_iHealth, error);
  needField(classes, "C_BaseEntity", "m_iTeamNum", o.C_BaseEntity_m_iTeamNum, error);
  needField(classes, "C_BaseEntity", "m_lifeState", o.C_BaseEntity_m_lifeState, error);
  needField(classes, "C_BaseEntity", "m_pGameSceneNode", o.C_BaseEntity_m_pGameSceneNode, error);
  needField(classes, "C_BaseModelEntity", "m_vecViewOffset", o.C_BaseModelEntity_m_vecViewOffset, error);
  needField(classes, "CGameSceneNode", "m_vecAbsOrigin", o.CGameSceneNode_m_vecAbsOrigin, error);
  needField(classes, "CGameSceneNode", "m_bDormant", o.CGameSceneNode_m_bDormant, error);
  needField(classes, "CSkeletonInstance", "m_modelState", o.CSkeletonInstance_m_modelState, error);
  needField(classes, "CEntityInstance", "m_pEntity", o.CEntityInstance_m_pEntity, error);
  needField(classes, "CEntityIdentity", "m_designerName", o.CEntityIdentity_m_designerName, error);

  const json* el = child(&layout, "entityList");
  need(el, "firstChunkPtrOffset", "cs2_layout.json entityList.firstChunkPtrOffset", o.entityListFirstChunkPtrOffset, error);
  need(el, "chunkShift", "cs2_layout.json entityList.chunkShift", o.entityListChunkShift, error);
  need(el, "entityStride", "cs2_layout.json entityList.entityStride", o.entityStride, error);
  need(el, "handleIndexMask", "cs2_layout.json entityList.handleIndexMask", o.handleIndexMask, error);
  need(el, "identityInstancePtrOffset", "cs2_layout.json entityList.identityInstancePtrOffset", o.identityInstancePtrOffset, error);
  need(child(&layout, "viewOffset"), "vec3OffsetInField", "cs2_layout.json viewOffset.vec3OffsetInField", o.viewOffsetVec3OffsetInField, error);
  if (const json* n = child(&layout, "controllerDesignerName"); n && n->is_string())
    o.controllerDesignerName = n->get<std::string>();
  else
    error += "missing/invalid: cs2_layout.json controllerDesignerName\n";

  const json* bones = child(&layout, "bones");
  need(bones, "boneArrayOffsetInModelState", "cs2_layout.json bones.boneArrayOffsetInModelState", o.boneArrayOffsetInModelState, error);
  need(bones, "boneStride", "cs2_layout.json bones.boneStride", o.boneStride, error);
  const json* joints = child(bones, "joints");
  for (int i = 0; i < kJointCount; ++i) {
    const char* name = jointName(static_cast<Joint>(i));
    const std::string what = std::string("cs2_layout.json bones.joints.") + name;
    need(joints, name, what.c_str(), o.jointBone[i], error);
  }

  // Aim candidates: never an error, empty optional when the dump lacks them.
  AimCandidates& a = o.aim;
  optNumber(client, "dwViewAngles", a.client_dwViewAngles);
  optNumber(client, "dwCSGOInput", a.client_dwCSGOInput);
  optionalField(classes, "C_BasePlayerPawn", "v_angle", a.pawn_v_angle);
  optionalField(classes, "C_CSPlayerPawn", "m_angEyeAngles", a.pawn_m_angEyeAngles);
  optionalField(classes, "C_CSPlayerPawn", "m_pAimPunchServices", a.pawn_m_pAimPunchServices);
  optionalField(classes, "C_BasePlayerPawn", "m_pCameraServices", a.pawn_m_pCameraServices);
  optionalField(classes, "C_BasePlayerPawn", "m_flFOVSensitivityAdjust", a.pawn_m_flFOVSensitivityAdjust);
  optionalField(classes, "C_CSPlayerPawn", "m_bIsScoped", a.pawn_m_bIsScoped);
  optionalField(classes, "C_CSPlayerPawn", "m_entitySpottedState", a.pawn_m_entitySpottedState);
  optionalField(classes, "EntitySpottedState_t", "m_bSpotted", a.spotted_m_bSpotted);
  optionalField(classes, "EntitySpottedState_t", "m_bSpottedByMask", a.spotted_m_bSpottedByMask);
  optionalField(classes, "CCSPlayer_AimPunchServices", "m_predictableBaseAngle", a.aimPunch_predictableBaseAngle);
  optionalField(classes, "CCSPlayer_AimPunchServices", "m_predictableBaseAngleVel", a.aimPunch_predictableBaseAngleVel);
  optionalField(classes, "CCSPlayer_AimPunchServices", "m_unpredictableBaseAngle", a.aimPunch_unpredictableBaseAngle);
  optionalField(classes, "CPlayer_CameraServices", "m_vecCsViewPunchAngle", a.camera_m_vecCsViewPunchAngle);
  optionalField(classes, "CGameSceneNode", "m_angAbsRotation", a.scene_m_angAbsRotation);
  optionalField(classes, "CCSPlayer_AimPunchServices", "m_predictableBaseTick", a.aimPunch_predictableBaseTick);
  optionalField(classes, "CCSPlayer_AimPunchServices", "m_predictableBaseTickInterpAmount",
                a.aimPunch_predictableBaseTickInterpAmount);
  optionalField(classes, "CCSPlayerBase_CameraServices", "m_iFOV", a.cameraBase_m_iFOV);
  optNumber(engine, "dwNetworkGameClient", a.engine2_dwNetworkGameClient);
  optNumber(engine, "dwNetworkGameClient_clientTickCount", a.netClient_clientTickCount);
  optNumber(engine, "dwNetworkGameClient_localPlayer", a.netClient_localPlayer);

  std::optional<std::int32_t> verifiedBuild;
  optNumber(child(&layout, "aimGates"), "spottedTimingVerifiedBuild", verifiedBuild);
  o.aimSpottedTimingVerifiedBuild = verifiedBuild.value_or(0);

  if (!error.empty()) return false;

  // Sanity bounds so a typo in the layout file cannot cause huge reads or shifts.
  if (o.entityListChunkShift == 0 || o.entityListChunkShift > 12) error += "entityList.chunkShift out of range\n";
  if (o.entityStride < 16 || o.entityStride > 1024) error += "entityList.entityStride out of range\n";
  if (o.boneStride < 12 || o.boneStride > 256) error += "bones.boneStride out of range\n";
  o.maxJointBone = *std::max_element(o.jointBone.begin(), o.jointBone.end());
  if (o.maxJointBone > 255) error += "bones.joints index above 255\n";
  return error.empty();
}

std::vector<std::string> aimMissingRequired(const Offsets& o) {
  std::vector<std::string> missing;
  if (!o.aim.client_dwViewAngles) missing.emplace_back("offsets.json client.dll.dwViewAngles");
  if (!o.aim.pawn_v_angle) missing.emplace_back("client_dll.json C_BasePlayerPawn.v_angle");
  if (!o.aim.pawn_m_bIsScoped) missing.emplace_back("client_dll.json C_CSPlayerPawn.m_bIsScoped");
  return missing;
}

std::vector<std::string> aimMissingForVisibleOnly(const Offsets& o) {
  std::vector<std::string> missing;
  if (!o.aim.pawn_m_entitySpottedState) missing.emplace_back("client_dll.json C_CSPlayerPawn.m_entitySpottedState");
  if (!o.aim.spotted_m_bSpottedByMask) missing.emplace_back("client_dll.json EntitySpottedState_t.m_bSpottedByMask");
  return missing;
}

bool aimSpottedTimingVerified(const Offsets& o) {
  return o.buildNumber != 0 && o.aimSpottedTimingVerifiedBuild == o.buildNumber;
}

}  // namespace cs2wall::cs2
