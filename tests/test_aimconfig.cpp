// Unit checks for aim/AimConfig clamping, Config JSON persistence of the aim section, and the aim
// readiness queries on cs2/Offsets (including the shipped offsets/ folder).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

#include <nlohmann/json.hpp>

#include "aim/AimConfig.h"
#include "config/Config.h"
#include "cs2/Offsets.h"

using namespace cs2wall;
using namespace cs2wall::aim;
namespace fs = std::filesystem;

static int g_failed = 0;
#define CHECK(cond)                                         \
  do {                                                      \
    if (!(cond)) {                                          \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);   \
      ++g_failed;                                           \
    }                                                       \
  } while (0)

static void writeFile(const fs::path& p, const std::string& text) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << text;
}

int main() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();

  // --- the shipped defaults are already inside every limit (clamp is a no-op on them) ---
  {
    AimConfig c;
    const AimConfig before = c;
    c.clamp();
    CHECK(c == before);
    CHECK(c.activePreset() == c.soft);
    CHECK(!c.enabled);                 // aim is off until the user turns it on
    CHECK(!c.mouseScale.valid());      // uncalibrated by default
    CHECK(!c.soft.visibleOnly && !c.soft.recoilCompensation);
    CHECK(!c.blatant.visibleOnly && !c.blatant.recoilCompensation);
    CHECK(c.soft.fovDegrees >= 3.0f && c.soft.fovDegrees <= 6.0f);
    CHECK(c.soft.reactionMinMs == 120.0f && c.soft.reactionMaxMs == 250.0f);
    c.mode = AimMode::Blatant;
    CHECK(c.activePreset() == c.blatant);
  }

  // --- clamping: ranges, NaN, inverted pairs, bad keys ---
  {
    AimConfig c;
    c.soft.fovDegrees = 90.0f;           // soft is limited to a small cone
    c.blatant.fovDegrees = 500.0f;       // blatant to 180
    c.soft.maxSpeedDegPerSec = 0.0f;     // soft must have a real speed cap
    c.blatant.maxSpeedDegPerSec = -5.0f; // blatant: <= 0 means unlimited
    c.soft.reactionMinMs = 300.0f;       // inverted pair is swapped
    c.soft.reactionMaxMs = 100.0f;
    c.soft.overshootChance = 4.0f;
    c.soft.tremorDegrees = nan;
    c.soft.aimPointOffsetUnits = inf;
    c.activationKey = 0;
    c.panicKey = 999;
    c.modeToggleKey = -3;
    c.mode = static_cast<AimMode>(7);
    c.clamp();
    CHECK(c.soft.fovDegrees == 15.0f);
    CHECK(c.blatant.fovDegrees == 180.0f);
    CHECK(c.soft.maxSpeedDegPerSec == 10.0f);
    CHECK(c.blatant.maxSpeedDegPerSec == 0.0f);
    CHECK(c.soft.reactionMinMs == 100.0f && c.soft.reactionMaxMs == 300.0f);
    CHECK(c.soft.overshootChance == 1.0f);
    CHECK(c.soft.tremorDegrees == softPreset().tremorDegrees);          // NaN -> default
    CHECK(c.soft.aimPointOffsetUnits == softPreset().aimPointOffsetUnits);  // inf -> default
    CHECK(c.activationKey == kVkXButton1);
    CHECK(c.panicKey == kVkEnd);
    CHECK(c.modeToggleKey == kVkF8);
    CHECK(c.mode == AimMode::Soft);
    c.panicKey = 0;       // "none" is a legal choice for the optional keys
    c.modeToggleKey = 0;
    c.clamp();
    CHECK(c.panicKey == 0 && c.modeToggleKey == 0);
  }

  // --- hitbox list is always a permutation with at least one enabled entry ---
  {
    AimPreset p = blatantPreset();
    p.hitboxPriority = {Hitbox::Chest, Hitbox::Chest, static_cast<Hitbox>(42), Hitbox::Head, Hitbox::Chest};
    p.hitboxEnabled = {false, true, true, true, true};  // Head (index 3) is the one that survives enabled
    normalizeHitboxes(p);
    CHECK(p.hitboxPriority[0] == Hitbox::Chest && p.hitboxEnabled[0] == false);  // first occurrence kept
    CHECK(p.hitboxPriority[1] == Hitbox::Head && p.hitboxEnabled[1] == true);    // next valid entry follows
    bool seen[kHitboxCount] = {};
    for (Hitbox h : p.hitboxPriority) seen[static_cast<int>(h)] = true;
    for (bool s : seen) CHECK(s);
    int enabled = 0;
    for (bool b : p.hitboxEnabled) enabled += b ? 1 : 0;
    CHECK(enabled >= 1);

    AimPreset none = softPreset();
    none.hitboxEnabled = {false, false, false, false, false};
    normalizeHitboxes(none);
    CHECK(none.hitboxEnabled[0] == true);
  }

  // --- hitbox <-> joint mapping and names ---
  {
    CHECK(jointFor(Hitbox::Head) == Joint::Head);
    CHECK(jointFor(Hitbox::Neck) == Joint::Neck);
    CHECK(jointFor(Hitbox::Chest) == Joint::Chest);
    CHECK(jointFor(Hitbox::Spine) == Joint::Spine);
    CHECK(jointFor(Hitbox::Pelvis) == Joint::Pelvis);
    Hitbox h = Hitbox::Head;
    CHECK(hitboxFromString("Spine", h) && h == Hitbox::Spine);
    CHECK(!hitboxFromString("spine", h) && !hitboxFromString(nullptr, h));
  }

  // --- calibrated scale is believed only when plausible, and only as a complete pair ---
  {
    CHECK(plausibleMouseScale({-0.022f, 0.022f}));
    CHECK(!plausibleMouseScale({0.0f, 0.022f}));
    CHECK(!plausibleMouseScale({0.022f, 50.0f}));
    CHECK(!plausibleMouseScale({1e-9f, 0.022f}));
    AimConfig c;
    c.mouseScale = {-0.022f, 0.022f};
    c.clamp();
    CHECK(c.mouseScale == MouseScale({-0.022f, 0.022f}));
    c.mouseScale = {-0.022f, 50.0f};
    c.clamp();
    CHECK(!c.mouseScale.valid());  // dropped as a pair, never half-trusted
  }

  // --- Config JSON: round trip, old files, wrong types ---
  {
    const fs::path dir = fs::temp_directory_path() / "cs2wall_test_aimconfig";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path file = dir / "config.json";
    std::string err;

    Config c;
    c.aim.enabled = true;
    c.aim.mode = AimMode::Blatant;
    c.aim.activationKey = 0x06;
    c.aim.panicKey = 0x2E;
    c.aim.modeToggleKey = 0x78;
    c.aim.drawFovCircle = false;
    c.aim.seed = 0xFEDCBA9876543210ull;
    c.aim.mouseScale = {-0.0225f, 0.0225f};
    c.aim.inputLatencyMs = 17.5f;
    c.aim.requireHiddenCursor = false;
    c.aim.soft.fovDegrees = 5.5f;
    c.aim.soft.hitboxPriority = {Hitbox::Head, Hitbox::Spine, Hitbox::Neck, Hitbox::Chest, Hitbox::Pelvis};
    c.aim.soft.hitboxEnabled = {true, false, true, false, true};
    c.aim.blatant.fovDegrees = 120.0f;
    c.aim.blatant.autoSwitch = false;
    c.aim.blatant.maxSpeedDegPerSec = 900.0f;
    c.clamp();
    CHECK(c.save(file, err));

    Config loaded;
    CHECK(Config::load(file, loaded, err));
    CHECK(loaded.aim == c.aim);
    CHECK(loaded.aim.seed == 0xFEDCBA9876543210ull);
    CHECK(loaded.aim.inputLatencyMs == 17.5f && !loaded.aim.requireHiddenCursor);

    AimConfig lat;  // latency is clamped, and NaN falls back to "not measured"
    lat.inputLatencyMs = 9999.0f;
    lat.clamp();
    CHECK(lat.inputLatencyMs == kMaxInputLatencyMs);
    lat.inputLatencyMs = nan;
    lat.clamp();
    CHECK(lat.inputLatencyMs == 0.0f);

    // A config written before the aim module existed loads with aim defaults.
    writeFile(file, R"({"showBox": false, "readHz": 90})");
    Config old;
    CHECK(Config::load(file, old, err));
    CHECK(!old.showBox && old.readHz == 90);
    CHECK(old.aim == AimConfig{});

    // Wrong types and unknown names fall back per key, they do not poison the section.
    writeFile(file, R"({"aim": {"enabled": "yes", "mode": "Nonsense", "activationKey": 6,
                       "soft": {"fovDegrees": "wide", "reactionMinMs": 130,
                                "hitboxes": [{"name": "Nope", "enabled": true}]},
                       "blatant": {"hitboxes": [{"name": "Pelvis", "enabled": true}]}}})");
    Config odd;
    CHECK(Config::load(file, odd, err));
    CHECK(!odd.aim.enabled);                              // wrong type kept the default
    CHECK(odd.aim.mode == AimMode::Soft);                 // unknown mode name kept the default
    CHECK(odd.aim.activationKey == 6);                    // valid sibling key still applied
    CHECK(odd.aim.soft.fovDegrees == softPreset().fovDegrees);
    CHECK(odd.aim.soft.reactionMinMs == 130.0f);
    CHECK(odd.aim.soft.hitboxPriority == softPreset().hitboxPriority);  // nothing usable: defaults
    CHECK(odd.aim.blatant.hitboxPriority[0] == Hitbox::Pelvis);         // partial list: padded
    CHECK(odd.aim.blatant.hitboxEnabled[0] == true);

    // A broken file is reported and leaves defaults.
    writeFile(file, "{ not json");
    Config broken;
    CHECK(!Config::load(file, broken, err) && !err.empty());
    CHECK(broken.aim == AimConfig{});
    fs::remove_all(dir, ec);
  }

  // --- aim readiness on the shipped offsets/ folder ---
  {
    cs2::Offsets o;
    std::string err;
    const fs::path shipped = CS2WALL_OFFSETS_DIR;
    CHECK(cs2::loadOffsets(shipped, o, err));
    if (!err.empty()) std::printf("loadOffsets error: %s\n", err.c_str());
    CHECK(cs2::aimMissingRequired(o).empty());
    CHECK(cs2::aimMissingForVisibleOnly(o).empty());
    CHECK(o.aim.client_dwViewAngles.has_value());
    CHECK(o.aimSpottedTimingVerifiedBuild == 0);      // the shipped file must not claim a verification
    CHECK(!cs2::aimSpottedTimingVerified(o));         // so "visible only" ships locked

    // The mark only counts when it matches the loaded build exactly.
    o.aimSpottedTimingVerifiedBuild = o.buildNumber;
    CHECK(cs2::aimSpottedTimingVerified(o));
    o.aimSpottedTimingVerifiedBuild = o.buildNumber - 1;
    CHECK(!cs2::aimSpottedTimingVerified(o));
    cs2::Offsets zero;
    CHECK(!cs2::aimSpottedTimingVerified(zero));      // build 0 never verifies

    // Remove dwViewAngles from a copy: the loader still succeeds, readiness names the gap.
    const fs::path tmp = fs::temp_directory_path() / "cs2wall_test_offsets";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::copy(shipped, tmp, fs::copy_options::recursive, ec);
    CHECK(!ec);
    {
      std::ifstream in(tmp / "offsets.json", std::ios::binary);
      nlohmann::json j = nlohmann::json::parse(in);
      in.close();
      j["client.dll"].erase("dwViewAngles");
      writeFile(tmp / "offsets.json", j.dump(2));
    }
    cs2::Offsets partial;
    CHECK(cs2::loadOffsets(tmp, partial, err));
    const auto missing = cs2::aimMissingRequired(partial);
    CHECK(missing.size() == 1);
    CHECK(!missing.empty() && missing[0].find("dwViewAngles") != std::string::npos);
    fs::remove_all(tmp, ec);
  }

  if (g_failed == 0) std::printf("all aimconfig checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
