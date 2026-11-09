#include "cs2/Cs2Reader.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/Log.h"

namespace cs2wall::cs2 {

namespace {
using namespace std::chrono_literals;

constexpr std::uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr std::uint32_t kMaxEntityIndex = 0x7FFF;  // 15-bit index space
constexpr float kMaxJointDistance = 200.0f;        // joints further than this from origin are rejected
constexpr float kMaxAbsCoord = 65536.0f;           // Source maps never exceed +-16384; generous

bool plausibleVec(const glm::vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
         std::fabs(v.x) < kMaxAbsCoord && std::fabs(v.y) < kMaxAbsCoord && std::fabs(v.z) < kMaxAbsCoord;
}
}  // namespace

const char* toString(ReaderState s) {
  switch (s) {
    case ReaderState::WaitingForGame: return "waiting for cs2.exe";
    case ReaderState::BuildMismatch: return "build mismatch (update offsets/)";
    case ReaderState::BadOffsets: return "offset outside module (update offsets/)";
    case ReaderState::LayoutUnverified: return "entity layout not verified";
    case ReaderState::Attached: return "attached";
  }
  return "?";
}

Cs2Reader::Cs2Reader(const Offsets& offsets, EntityBuffer& out, bool ignoreBuild)
    : o_(offsets), out_(out), ignoreBuild_(ignoreBuild) {}

void Cs2Reader::start() {
  if (thread_.joinable()) return;
  thread_ = std::jthread([this](std::stop_token st) { run(st); });
}

void Cs2Reader::stop() {
  if (thread_.joinable()) {
    thread_.request_stop();
    thread_.join();
  }
  detach();
}

void Cs2Reader::detach() {
  proc_.detach();
  client_ = {};
  engine_ = {};
  slotController_.fill(0);
  slotVerified_.fill(false);
  unverifiedStreak_ = 0;
  everVerified_ = false;
  gameWindow_.store(0, std::memory_order_relaxed);
}

void Cs2Reader::publishDetached() {
  Frame f;
  f.attached = false;
  f.stamp = std::chrono::steady_clock::now();
  out_.publish(f);
}

// Opens cs2.exe, locates client.dll / engine2.dll, checks identity, build and RVA ranges.
bool Cs2Reader::attachAndValidate() {
  if (!proc_.attach(L"cs2.exe")) {
    state_ = ReaderState::WaitingForGame;
    return false;
  }
  if (!proc_.findModule(L"client.dll", client_) || !proc_.findModule(L"engine2.dll", engine_)) {
    state_ = ReaderState::WaitingForGame;  // still loading
    proc_.detach();
    return false;
  }

  // Every RVA must fall inside its module before it is ever dereferenced.
  const bool inRange = client_.contains(client_.base + o_.client_dwEntityList, 8) &&
                       client_.contains(client_.base + o_.client_dwLocalPlayerPawn, 8) &&
                       client_.contains(client_.base + o_.client_dwViewMatrix, 64) &&
                       engine_.contains(engine_.base + o_.engine2_dwBuildNumber, 4);
  if (!inRange) {
    logf("offset RVA outside module: client size=0x%zx engine2 size=0x%zx", client_.size, engine_.size);
    state_ = ReaderState::BadOffsets;
    proc_.detach();
    return false;
  }

  std::int32_t build = 0;
  if (!proc_.read(engine_.base + o_.engine2_dwBuildNumber, build)) {
    state_ = ReaderState::WaitingForGame;
    proc_.detach();
    return false;
  }
  buildSeen_ = build;
  if (build != o_.buildNumber && !ignoreBuild_) {
    logf("build mismatch: game=%d offsets=%d (use --ignore-build to read anyway)", build, o_.buildNumber);
    state_ = ReaderState::BuildMismatch;
    proc_.detach();
    return false;
  }
  if (build != o_.buildNumber) logf("WARNING: build mismatch ignored (game=%d offsets=%d)", build, o_.buildNumber);

  logf("attached to cs2.exe pid=%lu client=0x%llx(0x%zx) engine2=0x%llx build=%d",
       proc_.pid(), static_cast<unsigned long long>(client_.base), client_.size,
       static_cast<unsigned long long>(engine_.base), build);
  state_ = ReaderState::Attached;
  return true;
}

void Cs2Reader::run(std::stop_token st) {
  using clock = std::chrono::steady_clock;
  auto lastWindowLookup = clock::time_point{};
  Frame frame;  // reused every tick; 25 KB, lives on this thread's stack

  while (!st.stop_requested()) {
    if (!proc_.isOpen()) {
      if (!attachAndValidate()) {
        publishDetached();
        std::this_thread::sleep_for(state() == ReaderState::WaitingForGame ? 500ms : 2000ms);
        continue;
      }
    }
    if (!proc_.stillRunning()) {
      logf("cs2.exe exited");
      detach();
      state_ = ReaderState::WaitingForGame;
      publishDetached();
      continue;
    }

    const auto now = clock::now();
    if (!gameWindow() || now - lastWindowLookup > 1s) {
      lastWindowLookup = now;
      gameWindow_.store(reinterpret_cast<std::uintptr_t>(findMainWindow(proc_.pid())),
                        std::memory_order_relaxed);
    }

    if (readFrame(frame)) {
      out_.publish(frame);
    } else {
      publishDetached();
      std::this_thread::sleep_for(100ms);  // transient (map change / loading): back off
      continue;
    }

    const int hz = std::clamp(readHz_.load(std::memory_order_relaxed), 10, 1000);
    std::this_thread::sleep_for(std::chrono::microseconds(1'000'000 / hz));
  }
}

std::uintptr_t Cs2Reader::entityByIndex(std::uintptr_t sys, std::uint32_t index) const {
  if (index == 0 || index > kMaxEntityIndex) return 0;
  const std::uint32_t chunk = index >> o_.entityListChunkShift;
  if (chunk >= 64) return 0;
  std::uint64_t chunkPtr = 0;
  if (!proc_.read(sys + o_.entityListFirstChunkPtrOffset + 8ull * chunk, chunkPtr) || !isUserPointer(chunkPtr))
    return 0;
  const std::uint32_t inChunk = index & ((1u << o_.entityListChunkShift) - 1u);
  std::uint64_t ent = 0;
  if (!proc_.read(chunkPtr + static_cast<std::uint64_t>(o_.entityStride) * inChunk + o_.identityInstancePtrOffset, ent) ||
      !isUserPointer(ent))
    return 0;
  return static_cast<std::uintptr_t>(ent);
}

// A controller is accepted only if its entity identity's designer name matches the expected
// class string. This catches a wrong chunk shift / stride / instance-pointer offset.
bool Cs2Reader::controllerVerified(int slot, std::uintptr_t controller) {
  if (slotController_[slot] == controller) return slotVerified_[slot];
  slotController_[slot] = controller;
  slotVerified_[slot] = false;

  std::uint64_t identity = 0, namePtr = 0;
  char name[48] = {};
  if (proc_.read(controller + o_.CEntityInstance_m_pEntity, identity) && isUserPointer(identity) &&
      proc_.read(identity + o_.CEntityIdentity_m_designerName, namePtr) && isUserPointer(namePtr) &&
      proc_.readString(namePtr, name, sizeof(name))) {
    slotVerified_[slot] = (o_.controllerDesignerName == name);
  }
  return slotVerified_[slot];
}

bool Cs2Reader::readPlayer(std::uintptr_t sys, int slot, std::uintptr_t localPawn, EntitySnapshot& e) {
  const std::uintptr_t controller = entityByIndex(sys, static_cast<std::uint32_t>(slot));
  if (!controller) {
    slotController_[slot] = 0;
    slotVerified_[slot] = false;
    return false;
  }
  if (!controllerVerified(slot, controller)) {
    ++unverifiedStreak_;
    return false;
  }
  everVerified_ = true;
  unverifiedStreak_ = 0;

  std::uint32_t handle = kInvalidHandle;
  if (!proc_.read(controller + o_.CCSPlayerController_m_hPlayerPawn, handle) || handle == kInvalidHandle) return false;
  const std::uintptr_t pawn = entityByIndex(sys, handle & o_.handleIndexMask);
  if (!pawn) return false;

  // Field widths confirmed in the typed dump (client_dll.hpp): m_iHealth int32, m_iTeamNum uint8,
  // m_lifeState uint8, m_bDormant bool, m_vecAbsOrigin vec3.
  std::int32_t health = 0;
  std::uint8_t team = 0, life = 0;
  std::uint64_t sceneNode = 0;
  if (!proc_.read(pawn + o_.C_BaseEntity_m_iHealth, health) || !proc_.read(pawn + o_.C_BaseEntity_m_iTeamNum, team) ||
      !proc_.read(pawn + o_.C_BaseEntity_m_lifeState, life) ||
      !proc_.read(pawn + o_.C_BaseEntity_m_pGameSceneNode, sceneNode) || !isUserPointer(sceneNode))
    return false;

  glm::vec3 origin{};
  std::uint8_t dormant = 0;
  if (!proc_.read(sceneNode + o_.CGameSceneNode_m_vecAbsOrigin, origin) ||
      !proc_.read(sceneNode + o_.CGameSceneNode_m_bDormant, dormant) || !plausibleVec(origin))
    return false;

  e = EntitySnapshot{};
  e.origin = origin;
  e.health = health;
  e.team = team;
  e.lifeState = life;
  e.dormant = dormant != 0;
  e.isLocal = (pawn == localPawn);
  e.slot = static_cast<std::uint8_t>(slot);
  if (o_.aim.pawn_m_entitySpottedState && o_.aim.spotted_m_bSpottedByMask) {
    std::uint64_t mask = 0;
    if (proc_.read(pawn + *o_.aim.pawn_m_entitySpottedState + *o_.aim.spotted_m_bSpottedByMask, mask)) {
      e.spottedByMask = mask;
      e.hasSpottedMask = true;
    }
  }
  proc_.readString(controller + o_.CBasePlayerController_m_iszPlayerName, e.name, sizeof(e.name));

  glm::vec3 viewOffset{};
  if (proc_.read(pawn + o_.C_BaseModelEntity_m_vecViewOffset + o_.viewOffsetVec3OffsetInField, viewOffset) &&
      plausibleVec(viewOffset) && viewOffset.z > 8.0f && viewOffset.z < 120.0f)
    e.viewOffset = viewOffset;  // else stays zero => renderer uses its fallback height

  // Skeleton: only worth reading for living, non-dormant players.
  if (health > 0 && !e.dormant) {
    std::uint64_t boneArray = 0;
    const std::uintptr_t modelState = sceneNode + o_.CSkeletonInstance_m_modelState;
    if (proc_.read(modelState + o_.boneArrayOffsetInModelState, boneArray) && isUserPointer(boneArray)) {
      constexpr std::size_t kMaxBytes = 256 * 64;
      const std::size_t bytes = static_cast<std::size_t>(o_.maxJointBone + 1) * o_.boneStride;
      alignas(16) static thread_local unsigned char buf[kMaxBytes];
      if (bytes <= kMaxBytes && proc_.read(boneArray, buf, bytes)) {
        bool ok = true;
        for (int j = 0; j < kJointCount; ++j) {
          glm::vec3 p;
          std::memcpy(&p, buf + static_cast<std::size_t>(o_.jointBone[j]) * o_.boneStride, sizeof(p));
          if (!plausibleVec(p) || glm::distance(p, origin) > kMaxJointDistance) {
            ok = false;
            break;
          }
          e.joints[j] = p;
        }
        e.hasJoints = ok;
      }
    }
  }
  return true;
}

bool Cs2Reader::readFrame(Frame& f) {
  f.attached = false;
  f.hasLocal = false;
  f.count = 0;
  f.stamp = std::chrono::steady_clock::now();

  std::uint64_t sys = 0, localPawn = 0;
  if (!proc_.read(client_.base + o_.client_dwEntityList, sys) || !isUserPointer(sys)) return false;
  proc_.read(client_.base + o_.client_dwLocalPlayerPawn, localPawn);  // zero when not in a match
  if (!proc_.read(client_.base + o_.client_dwViewMatrix, f.viewMatrixRaw.data(), sizeof(float) * 16)) return false;

  if (isUserPointer(localPawn)) {
    std::uint8_t team = 0;
    if (proc_.read(localPawn + o_.C_BaseEntity_m_iTeamNum, team)) {
      f.localTeam = team;
      f.hasLocal = true;
    }
  }

  for (int slot = 1; slot <= kMaxPlayers; ++slot) {
    EntitySnapshot& e = f.players[f.count];
    if (readPlayer(sys, slot, localPawn, e)) ++f.count;
  }
  f.localSlot = 0;
  for (int i = 0; i < f.count; ++i)
    if (f.players[i].isLocal) f.localSlot = f.players[i].slot;

  // Controllers existed but none passed the designer-name check: the assumed entity-list layout
  // does not match this build.
  if (!everVerified_ && unverifiedStreak_ >= 4) {
    if (state() != ReaderState::LayoutUnverified)
      logf("entity layout unverified: controllers found but designer name != '%s' (check offsets/cs2_layout.json)",
           o_.controllerDesignerName.c_str());
    state_ = ReaderState::LayoutUnverified;
  } else if (everVerified_) {
    state_ = ReaderState::Attached;
  }

  f.attached = true;
  return true;
}

}  // namespace cs2wall::cs2
