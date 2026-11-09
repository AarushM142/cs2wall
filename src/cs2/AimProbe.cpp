#include "cs2/AimProbe.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

#include <glm/glm.hpp>

#include "aim/AimMath.h"
#include "core/Log.h"
#include "cs2/Process.h"
#include "math/WorldToScreen.h"

namespace cs2wall::cs2 {

namespace {
using namespace std::chrono_literals;

constexpr float kDesyncDegrees = 1.0f;       // dwViewAngles vs pawn.v_angle disagreement
constexpr float kBodyHeightForOnScreen = 40.0f;  // game units above the feet, only for the on-screen test

// A watched triple of floats (QAngle) with min/max tracking.
struct Triple {
  const char* name;
  bool configured = false;
  bool readable = false;
  glm::vec3 now{};
  glm::vec3 lo{1e9f}, hi{-1e9f};
  int samples = 0;

  void update(bool ok, const glm::vec3& v) {
    readable = ok && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    if (!readable) return;
    now = v;
    lo = glm::min(lo, v);
    hi = glm::max(hi, v);
    ++samples;
  }
  float range() const { return samples ? glm::max(glm::max(hi.x - lo.x, hi.y - lo.y), hi.z - lo.z) : 0.0f; }
};

struct SpotTrack {
  bool seen = false;
  std::uint32_t slot = 0;
  bool isLocal = false;
  std::uint8_t team = 0;
  bool anySpotted = false;
  std::uint64_t orMask = 0;
};

struct ZoomState {
  bool scoped = false;
  float adjust = 0.0f;
  std::uint32_t cameraFov = 0;
  int samples = 0;
  double firstSeen = 0.0;
  bool sameAs(const ZoomState& o) const {
    return scoped == o.scoped && std::fabs(adjust - o.adjust) < 1e-4f && cameraFov == o.cameraFov;
  }
};

void printTriple(char* dst, std::size_t cap, const Triple& t) {
  if (!t.configured)
    std::snprintf(dst, cap, "%-17s n/a", t.name);
  else if (!t.readable)
    std::snprintf(dst, cap, "%-17s unreadable", t.name);
  else
    std::snprintf(dst, cap, "%-17s (%8.2f %8.2f %8.2f)", t.name, t.now.x, t.now.y, t.now.z);
}

// Instance pointer of entity `index` using the (verified) entity-list layout from Offsets.
std::uintptr_t entityByIndex(const Process& p, const Offsets& o, std::uint64_t sys, std::uint32_t index) {
  const std::uint32_t chunk = index >> o.entityListChunkShift;
  if (chunk >= 64) return 0;
  std::uint64_t chunkPtr = 0, ent = 0;
  if (!p.read(sys + o.entityListFirstChunkPtrOffset + 8ull * chunk, chunkPtr) || !isUserPointer(chunkPtr)) return 0;
  const std::uint32_t inChunk = index & ((1u << o.entityListChunkShift) - 1u);
  if (!p.read(chunkPtr + static_cast<std::uint64_t>(o.entityStride) * inChunk + o.identityInstancePtrOffset, ent) ||
      !isUserPointer(ent))
    return 0;
  return static_cast<std::uintptr_t>(ent);
}

bool groundTruthKeyDown() {
  return (GetAsyncKeyState(VK_XBUTTON1) & 0x8000) || (GetAsyncKeyState(VK_XBUTTON2) & 0x8000) ||
         (GetAsyncKeyState(VK_F9) & 0x8000);
}

// For each edge of `user`, the signed time to the nearest edge of `bit` (positive = bit changed later).
void printLatencies(const char* label, const std::vector<double>& user, const std::vector<double>& bit) {
  if (user.empty()) {
    logf("    %s: you never %s", label, label[0] == 'p' ? "pressed the key" : "released the key");
    return;
  }
  char line[400];
  int n = std::snprintf(line, sizeof(line), "    %s (your key edge -> nearest bit edge, + = bit later):", label);
  for (double u : user) {
    double best = 1e9;
    for (double b : bit)
      if (std::fabs(b - u) < std::fabs(best)) best = b - u;
    if (n < static_cast<int>(sizeof(line)) - 16)
      n += std::snprintf(line + n, sizeof(line) - n, std::fabs(best) < 5.0 ? " %+.2fs" : " none", best);
  }
  logf("%s", line);
}
}  // namespace

int runAimProbe(const Offsets& o, int seconds) {
  const AimCandidates& a = o.aim;
  Process proc;
  if (!proc.attach(L"cs2.exe")) {
    logf("aim-probe: cs2.exe is not running");
    return 2;
  }
  ModuleInfo client, engine;
  if (!proc.findModule(L"client.dll", client) || !proc.findModule(L"engine2.dll", engine)) {
    logf("aim-probe: client.dll / engine2.dll not loaded yet (join a match first)");
    return 2;
  }
  const std::int32_t build = proc.readOr<std::int32_t>(engine.base + o.engine2_dwBuildNumber, -1);
  if (build != o.buildNumber) {
    logf("aim-probe: game build %d != offsets build %d, refusing (fix offsets/ first)", build, o.buildNumber);
    return 3;
  }
  seconds = std::clamp(seconds, 3, 180);

  const bool netConfigured = a.engine2_dwNetworkGameClient && a.netClient_clientTickCount && a.netClient_localPlayer &&
                             engine.contains(engine.base + *a.engine2_dwNetworkGameClient, 8);
  logf("aim-probe: engine2 network client (tick + local player index) configured: %s", netConfigured ? "yes" : "NO");

  std::array<Triple, 8> t{{{"dwViewAngles"},
                           {"pawn.v_angle"},
                           {"pawn.eyeAngles"},
                           {"punch.predBase"},
                           {"punch.predVel"},
                           {"punch.unpredBase"},
                           {"camera.csViewPunch"},
                           {"matrix.forward"}}};
  t[7].configured = true;  // derived from the view matrix, always available
  double camDevMaxIdle = 0.0, camDevMaxAll = 0.0, camDevSum = 0.0;
  long camDevSamples = 0, camDevIdleSamples = 0;
  t[0].configured = a.client_dwViewAngles.has_value();
  t[1].configured = a.pawn_v_angle.has_value();
  t[2].configured = a.pawn_m_angEyeAngles.has_value();
  t[3].configured = a.pawn_m_pAimPunchServices && a.aimPunch_predictableBaseAngle;
  t[4].configured = a.pawn_m_pAimPunchServices && a.aimPunch_predictableBaseAngleVel;
  t[5].configured = a.pawn_m_pAimPunchServices && a.aimPunch_unpredictableBaseAngle;
  t[6].configured = a.pawn_m_pCameraServices && a.camera_m_vecCsViewPunchAngle;

  std::vector<ZoomState> zooms;
  zooms.reserve(32);
  ZoomState lastZoom;
  bool haveLastZoom = false;

  bool desync = false;
  int desyncEpisodes = 0, desyncSamples = 0;
  double desyncFirst = -1.0, desyncLast = -1.0;
  std::int32_t hpAtDesync = -1;

  std::int32_t punchTickGapMin = 1 << 30, punchTickGapMax = -(1 << 30);
  std::int32_t lastTick = -1, lastLocalIdx = -1, lastBaseTick = -1;
  int ourLocalSlot = 0;

  std::array<SpotTrack, 65> spot{};
  std::array<std::int8_t, 65> prevBit;
  prevBit.fill(-1);
  std::vector<double> keyRise, keyFall, bitRise, bitFall;
  keyRise.reserve(128);
  keyFall.reserve(128);
  bitRise.reserve(128);
  bitFall.reserve(128);
  long table[2][2] = {};  // [key held][any alive enemy on screen has the local bit set]
  long onScreenSamples = 0, onScreenWithBit = 0;
  bool prevKey = false, prevAnyBit = false;

  logf("aim-probe: watching for %d s. Hold the MOUSE SIDE BUTTON (or F9) while you can SEE an enemy on screen.", seconds);
  logf("aim-probe: also scope in and out a few times with the sniper. Nothing is written to the game.");

  const auto start = std::chrono::steady_clock::now();
  auto nextPrint = start;
  while (std::chrono::steady_clock::now() - start < std::chrono::seconds(seconds)) {
    if (!proc.stillRunning()) {
      logf("aim-probe: cs2.exe exited");
      return 2;
    }
    const double ts = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::uint64_t sys = 0, localPawn = 0;
    proc.read(client.base + o.client_dwEntityList, sys);
    proc.read(client.base + o.client_dwLocalPlayerPawn, localPawn);
    const bool haveLocal = isUserPointer(localPawn);

    // ---- view angles and punch candidates ----
    glm::vec3 v;
    auto rd = [&](Triple& tr, std::uintptr_t addr) { tr.update(proc.read(addr, v), v); };
    if (t[0].configured) rd(t[0], client.base + *a.client_dwViewAngles);

    std::int32_t hp = -1, baseTick = lastBaseTick;
    std::uint8_t life = 255, team = 0;
    ZoomState zoom;
    bool zoomOk = false;
    float interp = 0.0f;
    if (haveLocal) {
      proc.read(localPawn + o.C_BaseEntity_m_iHealth, hp);
      proc.read(localPawn + o.C_BaseEntity_m_lifeState, life);
      proc.read(localPawn + o.C_BaseEntity_m_iTeamNum, team);
      if (t[1].configured) rd(t[1], localPawn + *a.pawn_v_angle);
      if (t[2].configured) rd(t[2], localPawn + *a.pawn_m_angEyeAngles);
      std::uint64_t svc = 0;
      if (a.pawn_m_pAimPunchServices && proc.read(localPawn + *a.pawn_m_pAimPunchServices, svc) && isUserPointer(svc)) {
        if (t[3].configured) rd(t[3], svc + *a.aimPunch_predictableBaseAngle);
        if (t[4].configured) rd(t[4], svc + *a.aimPunch_predictableBaseAngleVel);
        if (t[5].configured) rd(t[5], svc + *a.aimPunch_unpredictableBaseAngle);
        if (a.aimPunch_predictableBaseTick) proc.read(svc + *a.aimPunch_predictableBaseTick, baseTick);
        if (a.aimPunch_predictableBaseTickInterpAmount) proc.read(svc + *a.aimPunch_predictableBaseTickInterpAmount, interp);
      } else {
        for (int i : {3, 4, 5}) t[i].readable = false;
      }
      std::uint64_t cam = 0;
      if (a.pawn_m_pCameraServices && proc.read(localPawn + *a.pawn_m_pCameraServices, cam) && isUserPointer(cam)) {
        if (t[6].configured) rd(t[6], cam + *a.camera_m_vecCsViewPunchAngle);
        if (a.cameraBase_m_iFOV) proc.read(cam + *a.cameraBase_m_iFOV, zoom.cameraFov);
      } else {
        t[6].readable = false;
      }
      std::uint8_t scoped = 0;
      if (a.pawn_m_flFOVSensitivityAdjust && a.pawn_m_bIsScoped &&
          proc.read(localPawn + *a.pawn_m_flFOVSensitivityAdjust, zoom.adjust) &&
          proc.read(localPawn + *a.pawn_m_bIsScoped, scoped) && std::isfinite(zoom.adjust)) {
        zoom.scoped = scoped != 0;
        zoomOk = true;
      }
    }

    // ---- why did the pawn's angle fields freeze earlier? log every disagreement with the view-angle global ----
    if (t[0].readable && t[1].readable) {
      const float dp = std::fabs(t[0].now.x - t[1].now.x);
      const float dy = std::fabs(aim::normalizeYaw(t[0].now.y - t[1].now.y));
      const bool d = dp > kDesyncDegrees || dy > kDesyncDegrees;
      if (d != desync) {
        desync = d;
        if (d) {
          ++desyncEpisodes;
          hpAtDesync = hp;
          if (desyncFirst < 0) desyncFirst = ts;
        }
        logf("t=%5.2fs EVENT view-angle sources %s: dwViewAngles(%.1f %.1f) v_angle(%.1f %.1f) hp=%d lifeState=%u", ts,
             d ? "DISAGREE" : "agree again", t[0].now.x, t[0].now.y, t[1].now.x, t[1].now.y, hp, life);
      }
      if (d) {
        ++desyncSamples;
        desyncLast = ts;
      }
    }

    // ---- zoom / scope ----
    if (zoomOk) {
      if (!haveLastZoom || !zoom.sameAs(lastZoom)) {
        logf("t=%5.2fs EVENT zoom: scoped=%d m_flFOVSensitivityAdjust=%.4f camera.m_iFOV=%u", ts, zoom.scoped ? 1 : 0,
             zoom.adjust, zoom.cameraFov);
        lastZoom = zoom;
        haveLastZoom = true;
      }
      auto it = std::find_if(zooms.begin(), zooms.end(), [&](const ZoomState& z) { return z.sameAs(zoom); });
      if (it == zooms.end() && zooms.size() < zooms.capacity()) {
        zoom.samples = 1;
        zoom.firstSeen = ts;
        zooms.push_back(zoom);
      } else if (it != zooms.end()) {
        ++it->samples;
      }
    }

    // ---- engine ticks and the engine's own idea of the local player index ----
    std::int32_t tick = -1, localIdx = -1;
    if (netConfigured) {
      std::uint64_t net = 0;
      if (proc.read(engine.base + *a.engine2_dwNetworkGameClient, net) && isUserPointer(net)) {
        proc.read(net + *a.netClient_clientTickCount, tick);
        proc.read(net + *a.netClient_localPlayer, localIdx);
      }
    }
    if (tick > 0 && baseTick > 0) {
      const std::int32_t gap = tick - baseTick;
      punchTickGapMin = std::min(punchTickGapMin, gap);
      punchTickGapMax = std::max(punchTickGapMax, gap);
    }
    lastTick = tick;
    lastLocalIdx = localIdx;
    lastBaseTick = baseTick;

    // ---- spotted state of every pawn + on-screen test + the player's own ground truth ----
    float raw[16] = {};
    const bool haveMatrix = proc.read(client.base + o.client_dwViewMatrix, raw, sizeof(raw));
    const glm::mat4 vp = math::matrixFromRowMajor(raw);
    const bool matrixOk = haveMatrix && math::validateMatrix(vp) == math::MatrixStatus::Ok;

    // Camera forward direction = xyz of the matrix's clip.w row (raw[12..14]); it is the direction the camera
    // actually looks, so it would include any view punch. Compared against the view-angle global.
    if (matrixOk) {
      const glm::vec3 f(raw[12], raw[13], raw[14]);
      const float len = glm::length(f);
      if (len > 0.98f && len < 1.02f) {
        const glm::vec3 n = f / len;
        aim::Angles cam;
        cam.pitch = std::atan2(-n.z, std::hypot(n.x, n.y)) * 57.29578f;
        cam.yaw = std::atan2(n.y, n.x) * 57.29578f;
        t[7].update(true, {cam.pitch, cam.yaw, len});
        if (t[0].readable) {
          const double dev = aim::angularDistance({t[0].now.x, t[0].now.y}, cam);
          camDevMaxAll = std::max(camDevMaxAll, dev);
          camDevSum += dev;
          ++camDevSamples;
          const bool idle = t[4].now == glm::vec3(0.0f) && t[6].now == glm::vec3(0.0f);
          if (idle) {
            camDevMaxIdle = std::max(camDevMaxIdle, dev);
            ++camDevIdleSamples;
          }
        }
      } else {
        t[7].readable = false;
      }
    }

    struct PawnNow {
      std::uint32_t slot;
      std::uint8_t team;
      std::int32_t hp;
      std::uint64_t mask;
      glm::vec3 origin;
      bool isLocal;
    };
    std::array<PawnNow, 64> now{};
    int nowCount = 0;
    if (isUserPointer(sys) && a.pawn_m_entitySpottedState && a.spotted_m_bSpotted && a.spotted_m_bSpottedByMask) {
      for (std::uint32_t slot = 1; slot <= 64; ++slot) {
        const std::uintptr_t controller = entityByIndex(proc, o, sys, slot);
        if (!controller) continue;
        std::uint32_t handle = 0xFFFFFFFFu;
        if (!proc.read(controller + o.CCSPlayerController_m_hPlayerPawn, handle) || handle == 0xFFFFFFFFu) continue;
        const std::uintptr_t pawn = entityByIndex(proc, o, sys, handle & o.handleIndexMask);
        if (!pawn) continue;
        std::uint8_t pteam = 0, spotted = 0;
        std::int32_t php = 0;
        std::uint64_t mask = 0, node = 0;
        glm::vec3 origin{};
        const std::uintptr_t base = pawn + *a.pawn_m_entitySpottedState;
        if (!proc.read(pawn + o.C_BaseEntity_m_iTeamNum, pteam) || !proc.read(pawn + o.C_BaseEntity_m_iHealth, php) ||
            !proc.read(base + *a.spotted_m_bSpotted, spotted) || !proc.read(base + *a.spotted_m_bSpottedByMask, mask) ||
            !proc.read(pawn + o.C_BaseEntity_m_pGameSceneNode, node) || !isUserPointer(node) ||
            !proc.read(node + o.CGameSceneNode_m_vecAbsOrigin, origin))
          continue;
        SpotTrack& s = spot[slot];
        s.seen = true;
        s.slot = slot;
        s.team = pteam;
        s.anySpotted |= spotted != 0;
        s.orMask |= mask;
        const bool isLocal = (pawn == localPawn);
        s.isLocal |= isLocal;
        if (isLocal) ourLocalSlot = static_cast<int>(slot);
        now[nowCount++] = {slot, pteam, php, mask, origin, isLocal};
      }
    }

    // The slot-1 bit mapping inferred from the first probe; the engine's local player index cross-checks it.
    bool anyBit = false, anyBitOnScreen = false, anyOnScreen = false;
    if (ourLocalSlot > 0 && matrixOk) {
      const unsigned localBit = static_cast<unsigned>(ourLocalSlot - 1);
      for (int i = 0; i < nowCount; ++i) {
        const PawnNow& p = now[i];
        if (p.isLocal || p.team == team || p.hp <= 0) continue;  // alive enemies only
        const bool bit = ((p.mask >> localBit) & 1ull) != 0;
        glm::vec2 s;
        const bool onScreen =
            math::worldToScreen(vp, p.origin + glm::vec3(0.0f, 0.0f, kBodyHeightForOnScreen), {1.0f, 1.0f}, s) ==
            math::ProjectResult::Ok;
        anyBit |= bit;
        anyOnScreen |= onScreen;
        anyBitOnScreen |= (bit && onScreen);
        if (prevBit[p.slot] != static_cast<std::int8_t>(bit)) {
          if (prevBit[p.slot] >= 0)
            logf("t=%5.2fs EVENT local-spotted bit of enemy slot %u (team %u): %d -> %d  onScreen=%d", ts, p.slot, p.team,
                 prevBit[p.slot], bit ? 1 : 0, onScreen ? 1 : 0);
          prevBit[p.slot] = static_cast<std::int8_t>(bit);
        }
      }
    }
    const bool key = groundTruthKeyDown();
    if (key != prevKey) {
      (key ? keyRise : keyFall).push_back(ts);
      logf("t=%5.2fs EVENT you %s the 'I can see an enemy' key", ts, key ? "PRESSED" : "released");
      prevKey = key;
    }
    if (anyBitOnScreen != prevAnyBit) {
      (anyBitOnScreen ? bitRise : bitFall).push_back(ts);
      prevAnyBit = anyBitOnScreen;
    }
    if (ourLocalSlot > 0 && matrixOk) {
      ++table[key ? 1 : 0][anyBitOnScreen ? 1 : 0];
      onScreenSamples += anyOnScreen ? 1 : 0;
      onScreenWithBit += anyBitOnScreen ? 1 : 0;
    }

    const auto nowTp = std::chrono::steady_clock::now();
    if (nowTp >= nextPrint) {
      nextPrint = nowTp + 500ms;
      char buf[8][96];
      for (int i = 0; i < 8; ++i) printTriple(buf[i], sizeof(buf[i]), t[i]);
      logf("t=%5.1fs  %s | %s | %s", ts, buf[0], buf[1], buf[2]);
      logf("        %s | %s | %s | %s | %s", buf[3], buf[4], buf[5], buf[6], buf[7]);
      logf("        hp=%d life=%u scoped=%d fovAdjust=%.4f camFOV=%u | clientTick=%d punchBaseTick=%d gap=%d | engineLocalIdx=%d",
           hp, life, zoom.scoped ? 1 : 0, zoom.adjust, zoom.cameraFov, tick, baseTick, (tick > 0 && baseTick > 0) ? tick - baseTick : 0,
           localIdx);
    }
    std::this_thread::sleep_for(20ms);
  }

  // ================= summary =================
  logf("");
  logf("aim-probe: SUMMARY");
  for (const Triple& tr : t) {
    if (!tr.configured)
      logf("  %-17s not in dump", tr.name);
    else if (tr.samples == 0)
      logf("  %-17s never readable", tr.name);
    else
      logf("  %-17s range %8.2f  pitch[%7.2f..%7.2f] yaw[%8.2f..%8.2f]%s", tr.name, tr.range(), tr.lo.x, tr.hi.x, tr.lo.y,
           tr.hi.y, tr.range() > 0.01f ? "  <== CHANGED" : "  (constant)");
  }

  logf("  CAMERA vs VIEW ANGLES: matrix.forward (pitch, yaw, |f|) against dwViewAngles over %ld samples: mean %.3f deg, "
       "max %.3f deg; with no punch active (%ld samples) max %.3f deg",
       camDevSamples, camDevSamples ? camDevSum / static_cast<double>(camDevSamples) : 0.0, camDevMaxAll, camDevIdleSamples,
       camDevMaxIdle);
  logf("  ZOOM states seen (scoped / m_flFOVSensitivityAdjust / camera.m_iFOV):");
  if (zooms.empty()) logf("    none readable");
  for (const ZoomState& z : zooms)
    logf("    scoped=%d  adjust=%.4f  camFOV=%u   (%d samples, first at %.1fs)", z.scoped ? 1 : 0, z.adjust, z.cameraFov,
         z.samples, z.firstSeen);

  logf("  PAWN-FIELD FREEZE: %d episode(s), %d samples, first %.1fs last %.1fs, hp at the start of the last episode=%d",
       desyncEpisodes, desyncSamples, desyncFirst, desyncLast, hpAtDesync);

  logf("  RECOIL TICKS: client tick - punch base tick ranged %d .. %d over the run (last client tick %d)",
       punchTickGapMin > punchTickGapMax ? 0 : punchTickGapMin, punchTickGapMin > punchTickGapMax ? 0 : punchTickGapMax,
       lastTick);

  logf("  LOCAL SLOT: found by pawn match = %d  =>  bit index %d ; engine localPlayer index = %d%s", ourLocalSlot,
       ourLocalSlot - 1, lastLocalIdx,
       (ourLocalSlot > 0 && lastLocalIdx == ourLocalSlot - 1) ? "  (matches: bit = slot-1 CONFIRMED by the engine)" : "  (does NOT match slot-1)");

  logf("  VISIBILITY vs your key (per 20 ms sample; 'bit' = alive enemy ON SCREEN with the local bit set):");
  logf("                         bit=0        bit=1");
  logf("    key released    %10ld   %10ld", table[0][0], table[0][1]);
  logf("    key held        %10ld   %10ld", table[1][0], table[1][1]);
  logf("    enemy on screen (any LOS): %ld samples, of which bit set: %ld", onScreenSamples, onScreenWithBit);
  printLatencies("pressed", keyRise, bitRise);
  printLatencies("released", keyFall, bitFall);

  logf("  spotted state per pawn (OR of every sample; L = local; bit n <-> slot n+1):");
  int listed = 0;
  for (const SpotTrack& s : spot) {
    if (!s.seen) continue;
    ++listed;
    logf("    slot %2u%s team %u  m_bSpotted ever=%d  spottedByMask=0x%016llx", s.slot, s.isLocal ? " L" : "  ", s.team,
         s.anySpotted, static_cast<unsigned long long>(s.orMask));
  }
  if (!listed) logf("    (no pawns readable)");
  logf("aim-probe: done. Send me this whole output.");
  return 0;
}

}  // namespace cs2wall::cs2
