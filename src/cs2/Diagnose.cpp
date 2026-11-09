#include "cs2/Diagnose.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/Log.h"
#include "cs2/Process.h"
#include "math/WorldToScreen.h"

namespace cs2wall::cs2 {

namespace {
struct Candidate {
  std::uint32_t chunkPtrOffset;
  std::uint32_t stride;
  int nonNull = 0;
  int verified = 0;
  char sampleName[48] = {};  // first designer name seen that did NOT match (for orientation)
};

// Same chain the reader uses, with the layout values passed in instead of taken from Offsets.
std::uintptr_t entityAt(const Process& p, const Offsets& o, std::uintptr_t sys, std::uint32_t index,
                        std::uint32_t chunkPtrOffset, std::uint32_t stride) {
  const std::uint32_t chunk = index >> o.entityListChunkShift;
  std::uint64_t chunkPtr = 0, ent = 0;
  if (!p.read(sys + chunkPtrOffset + 8ull * chunk, chunkPtr) || !isUserPointer(chunkPtr)) return 0;
  const std::uint32_t inChunk = index & ((1u << o.entityListChunkShift) - 1u);
  if (!p.read(chunkPtr + static_cast<std::uint64_t>(stride) * inChunk + o.identityInstancePtrOffset, ent) ||
      !isUserPointer(ent))
    return 0;
  return static_cast<std::uintptr_t>(ent);
}

bool designerName(const Process& p, const Offsets& o, std::uintptr_t entity, char* buf, std::size_t cap) {
  std::uint64_t identity = 0, namePtr = 0;
  buf[0] = '\0';
  return p.read(entity + o.CEntityInstance_m_pEntity, identity) && isUserPointer(identity) &&
         p.read(identity + o.CEntityIdentity_m_designerName, namePtr) && isUserPointer(namePtr) &&
         p.readString(namePtr, buf, cap);
}
}  // namespace

int runDiagnose(const Offsets& o) {
  Process proc;
  if (!proc.attach(L"cs2.exe")) {
    logf("diagnose: cs2.exe is not running");
    return 2;
  }
  ModuleInfo client, engine;
  if (!proc.findModule(L"client.dll", client) || !proc.findModule(L"engine2.dll", engine)) {
    logf("diagnose: client.dll / engine2.dll not loaded yet (start a match first)");
    return 2;
  }
  const std::int32_t build = proc.readOr<std::int32_t>(engine.base + o.engine2_dwBuildNumber, -1);
  logf("diagnose: game build %d, offsets dump build %d", build, o.buildNumber);

  std::uint64_t sys = 0;
  proc.read(client.base + o.client_dwEntityList, sys);
  logf("diagnose: client+0x%llx (dwEntityList) -> 0x%llx", static_cast<unsigned long long>(o.client_dwEntityList),
       static_cast<unsigned long long>(sys));
  if (!isUserPointer(sys)) {
    logf("diagnose: dwEntityList does not hold a valid pointer: this RVA is stale for the running build.");
    logf("          Not in a match yet? Load into a map first, then retry. Otherwise refresh offsets/ from a newer dump.");
    return 3;
  }

  // Grid of layout hypotheses. The designer-name check decides which one is right.
  constexpr std::array<std::uint32_t, 3> chunkOffsets = {0x8, 0x10, 0x18};
  constexpr std::array<std::uint32_t, 7> strides = {0x60, 0x68, 0x70, 0x78, 0x80, 0x88, 0x90};
  std::array<Candidate, chunkOffsets.size() * strides.size()> grid{};
  int n = 0;
  for (std::uint32_t co : chunkOffsets)
    for (std::uint32_t st : strides) grid[n++] = Candidate{co, st};

  char name[48];
  for (Candidate& c : grid) {
    for (std::uint32_t idx = 1; idx <= 64; ++idx) {
      const std::uintptr_t ent = entityAt(proc, o, sys, idx, c.chunkPtrOffset, c.stride);
      if (!ent) continue;
      ++c.nonNull;
      if (designerName(proc, o, ent, name, sizeof(name))) {
        if (o.controllerDesignerName == name)
          ++c.verified;
        else if (!c.sampleName[0])
          std::snprintf(c.sampleName, sizeof(c.sampleName), "%s", name);
      }
    }
  }

  const Candidate* best = nullptr;
  logf("diagnose: layout grid (slots 1..64, expecting designer name '%s'):", o.controllerDesignerName.c_str());
  for (const Candidate& c : grid) {
    if (c.nonNull == 0) continue;
    logf("  chunkPtrOffset=0x%02x stride=0x%02x  nonNull=%2d  verified=%2d  other-name-sample='%s'", c.chunkPtrOffset,
         c.stride, c.nonNull, c.verified, c.sampleName);
    if (c.verified > 0 && (!best || c.verified > best->verified)) best = &c;
  }

  if (!best) {
    logf("diagnose: NO layout in the grid verified.");
    logf("  Likely causes, in order: (1) not in a match with players yet (load a map with bots), (2) dwEntityList");
    logf("  or the CEntityInstance/CEntityIdentity offsets moved in build %d, (3) chunkShift or instance-pointer", build);
    logf("  offset differ from cs2_layout.json. Send me this output.");
    return 4;
  }

  logf("diagnose: BEST = chunkPtrOffset=0x%x stride=0x%x (%d controllers verified)", best->chunkPtrOffset, best->stride,
       best->verified);
  logf("diagnose: set in offsets/cs2_layout.json -> entityList.firstChunkPtrOffset = %u, entityList.entityStride = %u",
       best->chunkPtrOffset, best->stride);

  // Local pawn and view matrix come from two more RVAs of the same dump; check them too.
  std::uint64_t localPawn = 0;
  proc.read(client.base + o.client_dwLocalPlayerPawn, localPawn);
  float raw[16] = {};
  const bool haveMatrix = proc.read(client.base + o.client_dwViewMatrix, raw, sizeof(raw));
  const glm::mat4 vp = math::matrixFromRowMajor(raw);
  logf("diagnose: view matrix @ client+0x%llx -> %s", static_cast<unsigned long long>(o.client_dwViewMatrix),
       haveMatrix ? math::toString(math::validateMatrix(vp)) : "unreadable");
  if (haveMatrix)
    for (int r = 0; r < 4; ++r)
      logf("    [% .4f % .4f % .4f % .4f]", raw[r * 4], raw[r * 4 + 1], raw[r * 4 + 2], raw[r * 4 + 3]);
  logf("diagnose: dwLocalPlayerPawn @ client+0x%llx -> 0x%llx", static_cast<unsigned long long>(o.client_dwLocalPlayerPawn),
       static_cast<unsigned long long>(localPawn));

  logf("diagnose: players found with that layout (clip.w > 0 means in front of the camera):");
  bool localMatched = false;
  struct BoneSample {
    std::uint64_t bones;
    glm::vec3 origin;
    float yaw;
  };
  BoneSample sample[2] = {};
  int sampleCount = 0;
  for (std::uint32_t idx = 1; idx <= 64; ++idx) {
    const std::uintptr_t ent = entityAt(proc, o, sys, idx, best->chunkPtrOffset, best->stride);
    if (!ent || !designerName(proc, o, ent, name, sizeof(name)) || o.controllerDesignerName != name) continue;
    char player[kNameLen] = {};
    proc.readString(ent + o.CBasePlayerController_m_iszPlayerName, player, sizeof(player));
    std::uint32_t handle = 0xFFFFFFFFu;
    proc.read(ent + o.CCSPlayerController_m_hPlayerPawn, handle);
    std::uintptr_t pawn = handle == 0xFFFFFFFFu ? 0 : entityAt(proc, o, sys, handle & o.handleIndexMask, best->chunkPtrOffset, best->stride);
    std::int32_t health = -1;
    std::uint8_t team = 0xFF;
    glm::vec3 origin{};
    std::uint64_t node = 0;
    if (pawn) {
      proc.read(pawn + o.C_BaseEntity_m_iHealth, health);
      proc.read(pawn + o.C_BaseEntity_m_iTeamNum, team);
      if (proc.read(pawn + o.C_BaseEntity_m_pGameSceneNode, node)) proc.read(node + o.CGameSceneNode_m_vecAbsOrigin, origin);
    }
    const bool isLocal = pawn && pawn == localPawn;
    localMatched |= isLocal;
    const glm::vec4 clip = vp * glm::vec4(origin, 1.0f);
    logf("  slot %2u name='%s' pawn=0x%llx hp=%d team=%u origin=(%.0f %.0f %.0f) clip.w=%.1f%s", idx, player,
         static_cast<unsigned long long>(pawn), health, team, origin.x, origin.y, origin.z, clip.w,
         isLocal ? "  <== LOCAL" : "");

    // Assumption checks for the skeleton and eye offset: heights are relative to the feet origin.
    if (pawn && node) {
      glm::vec3 viewOffset{};
      proc.read(pawn + o.C_BaseModelEntity_m_vecViewOffset + o.viewOffsetVec3OffsetInField, viewOffset);
      std::uint64_t boneArray = 0;
      char joints[160] = "bone array unreadable";
      if (proc.read(node + o.CSkeletonInstance_m_modelState + o.boneArrayOffsetInModelState, boneArray) &&
          isUserPointer(boneArray)) {
        int len = 0;
        joints[0] = '\0';
        for (Joint j : {Joint::Head, Joint::Neck, Joint::Pelvis, Joint::HandL, Joint::HandR, Joint::FootL, Joint::FootR}) {
          glm::vec3 p{};
          proc.read(boneArray + static_cast<std::uint64_t>(o.jointBone[static_cast<int>(j)]) * o.boneStride, p);
          len += std::snprintf(joints + len, sizeof(joints) - len, "%s(dx%.0f dy%.0f dz%.0f) ", jointName(j),
                               p.x - origin.x, p.y - origin.y, p.z - origin.z);
          if (len >= static_cast<int>(sizeof(joints)) - 1) break;
        }
      }
      logf("          viewOffset=(%.1f %.1f %.1f)  %s", viewOffset.x, viewOffset.y, viewOffset.z, joints);

      // Remember up to two standing, living, non-local players for the bone table below.
      if (!isLocal && health > 0 && viewOffset.z >= 63.0f && isUserPointer(boneArray) && sampleCount < 2) {
        glm::vec3 rot{};  // CGameSceneNode.m_angAbsRotation: pitch, yaw, roll in degrees
        proc.read(node + 212, rot);  // 212 = CGameSceneNode::m_angAbsRotation in the dump (client_dll.json)
        sample[sampleCount++] = {boneArray, origin, rot.y};
      }
    }
  }

  // Bone table: every bone in the array as (horizontal distance from origin, height above origin),
  // for two standing players. Horizontal distance and height do not depend on facing, so the same
  // bone should look similar in both columns. Used to choose cs2_layout.json joint indices.
  if (sampleCount == 2) {
    logf("diagnose: bone table in each player's facing frame: fwd / left / up, relative to the feet origin");
    logf("          (yaw from CGameSceneNode.m_angAbsRotation[1]; A=%.0f deg, B=%.0f deg)", sample[0].yaw, sample[1].yaw);
    for (int b = 0; b < 34; ++b) {
      char col[2][48];
      for (int s = 0; s < 2; ++s) {
        glm::vec3 p{};
        if (proc.read(sample[s].bones + static_cast<std::uint64_t>(b) * o.boneStride, p) && std::isfinite(p.x) &&
            std::isfinite(p.y) && std::isfinite(p.z)) {
          const glm::vec3 d = p - sample[s].origin;
          const float yaw = glm::radians(sample[s].yaw);
          const float fwd = d.x * std::cos(yaw) + d.y * std::sin(yaw);
          const float left = -d.x * std::sin(yaw) + d.y * std::cos(yaw);
          std::snprintf(col[s], sizeof(col[s]), "f%6.1f l%6.1f u%6.1f", fwd, left, d.z);
        } else {
          std::snprintf(col[s], sizeof(col[s]), "unreadable");
        }
      }
      logf("  bone %2d: %-26s | %-26s", b, col[0], col[1]);
    }
  } else {
    logf("diagnose: bone table skipped (need two standing living non-local players, found %d)", sampleCount);
  }
  logf("diagnose: dwLocalPlayerPawn %s", localMatched ? "matches a verified pawn (OK)" : "matched no pawn (stale RVA, or not spawned)");
  return 0;
}

}  // namespace cs2wall::cs2
