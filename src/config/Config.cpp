#include "config/Config.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

namespace cs2wall {

namespace {
using json = nlohmann::json;

template <class T>
void get(const json& j, const char* key, T& dst) {
  auto it = j.find(key);
  if (it == j.end()) return;
  try {
    dst = it->get<T>();
  } catch (const json::exception&) {
    // wrong type for this key: keep the default
  }
}

void getColor(const json& j, const char* key, Color& dst) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_array() || it->size() != 4) return;
  Color c{};
  for (int i = 0; i < 4; ++i) {
    if (!(*it)[i].is_number()) return;
    c[i] = (*it)[i].get<float>();
  }
  dst = c;
}

float clampf(float v, float lo, float hi, float fallback) {
  return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

void clampColor(Color& c) {
  for (float& v : c) v = clampf(v, 0.0f, 1.0f, 1.0f);
}

// ---- aim section ----

json presetToJson(const aim::AimPreset& p) {
  json j;
  j["fovDegrees"] = p.fovDegrees;
  j["maxSpeedDegPerSec"] = p.maxSpeedDegPerSec;
  j["minDurationMs"] = p.minDurationMs;
  j["trackingTauMs"] = p.trackingTauMs;
  j["reactionMinMs"] = p.reactionMinMs;
  j["reactionMaxMs"] = p.reactionMaxMs;
  j["switchDelayMinMs"] = p.switchDelayMinMs;
  j["switchDelayMaxMs"] = p.switchDelayMaxMs;
  j["overshootChance"] = p.overshootChance;
  j["overshootDegrees"] = p.overshootDegrees;
  j["tremorDegrees"] = p.tremorDegrees;
  j["aimPointOffsetUnits"] = p.aimPointOffsetUnits;
  j["switchHysteresisDegrees"] = p.switchHysteresisDegrees;
  j["autoSwitch"] = p.autoSwitch;
  j["visibleOnly"] = p.visibleOnly;
  j["recoilCompensation"] = p.recoilCompensation;
  json boxes = json::array();  // priority order, first entry is tried first
  for (int i = 0; i < aim::kHitboxCount; ++i)
    boxes.push_back({{"name", aim::toString(p.hitboxPriority[i])}, {"enabled", p.hitboxEnabled[i]}});
  j["hitboxes"] = boxes;
  return j;
}

void loadPreset(const json& j, aim::AimPreset& p) {
  get(j, "fovDegrees", p.fovDegrees);
  get(j, "maxSpeedDegPerSec", p.maxSpeedDegPerSec);
  get(j, "minDurationMs", p.minDurationMs);
  get(j, "trackingTauMs", p.trackingTauMs);
  get(j, "reactionMinMs", p.reactionMinMs);
  get(j, "reactionMaxMs", p.reactionMaxMs);
  get(j, "switchDelayMinMs", p.switchDelayMinMs);
  get(j, "switchDelayMaxMs", p.switchDelayMaxMs);
  get(j, "overshootChance", p.overshootChance);
  get(j, "overshootDegrees", p.overshootDegrees);
  get(j, "tremorDegrees", p.tremorDegrees);
  get(j, "aimPointOffsetUnits", p.aimPointOffsetUnits);
  get(j, "switchHysteresisDegrees", p.switchHysteresisDegrees);
  get(j, "autoSwitch", p.autoSwitch);
  get(j, "visibleOnly", p.visibleOnly);
  get(j, "recoilCompensation", p.recoilCompensation);

  auto it = j.find("hitboxes");
  if (it == j.end() || !it->is_array()) return;
  std::array<aim::Hitbox, aim::kHitboxCount> order;
  order.fill(aim::Hitbox::Count);  // holes: normalizeHitboxes() fills them with the missing hitboxes
  std::array<bool, aim::kHitboxCount> enabled{};
  int n = 0;
  for (const json& e : *it) {
    if (n >= aim::kHitboxCount) break;
    if (!e.is_object()) continue;
    std::string name;
    get(e, "name", name);
    aim::Hitbox h;
    if (!aim::hitboxFromString(name.c_str(), h)) continue;
    bool on = false;
    get(e, "enabled", on);
    order[n] = h;
    enabled[n] = on;
    ++n;
  }
  if (n == 0) return;  // nothing usable in the file: keep the defaults
  p.hitboxPriority = order;
  p.hitboxEnabled = enabled;
  aim::normalizeHitboxes(p);
}

json aimToJson(const aim::AimConfig& a) {
  json j;
  j["enabled"] = a.enabled;
  j["mode"] = aim::toString(a.mode);
  j["activationKey"] = a.activationKey;
  j["panicKey"] = a.panicKey;
  j["modeToggleKey"] = a.modeToggleKey;
  j["drawFovCircle"] = a.drawFovCircle;
  j["showDebugStats"] = a.showDebugStats;
  j["seed"] = a.seed;
  j["inputLatencyMs"] = a.inputLatencyMs;
  j["requireHiddenCursor"] = a.requireHiddenCursor;
  j["mouseScale"] = {{"yawPerCountX", a.mouseScale.yawPerCountX}, {"pitchPerCountY", a.mouseScale.pitchPerCountY}};
  j["soft"] = presetToJson(a.soft);
  j["blatant"] = presetToJson(a.blatant);
  return j;
}

void loadAim(const json& j, aim::AimConfig& a) {
  get(j, "enabled", a.enabled);
  std::string mode;
  get(j, "mode", mode);
  if (mode == "Soft") a.mode = aim::AimMode::Soft;
  if (mode == "Blatant") a.mode = aim::AimMode::Blatant;
  get(j, "activationKey", a.activationKey);
  get(j, "panicKey", a.panicKey);
  get(j, "modeToggleKey", a.modeToggleKey);
  get(j, "drawFovCircle", a.drawFovCircle);
  get(j, "showDebugStats", a.showDebugStats);
  get(j, "seed", a.seed);
  get(j, "inputLatencyMs", a.inputLatencyMs);
  get(j, "requireHiddenCursor", a.requireHiddenCursor);
  if (auto s = j.find("mouseScale"); s != j.end() && s->is_object()) {
    get(*s, "yawPerCountX", a.mouseScale.yawPerCountX);
    get(*s, "pitchPerCountY", a.mouseScale.pitchPerCountY);
  }
  if (auto s = j.find("soft"); s != j.end() && s->is_object()) loadPreset(*s, a.soft);
  if (auto s = j.find("blatant"); s != j.end() && s->is_object()) loadPreset(*s, a.blatant);
}
}  // namespace

void Config::clamp() {
  lineThickness = clampf(lineThickness, 0.5f, 8.0f, 1.5f);
  boxWidthRatio = clampf(boxWidthRatio, 0.2f, 1.5f, 0.5f);
  boxTopPadding = clampf(boxTopPadding, 0.0f, 40.0f, 8.0f);
  fallbackHeight = clampf(fallbackHeight, 30.0f, 120.0f, 72.0f);
  maxDistanceMeters = clampf(maxDistanceMeters, 0.0f, 5000.0f, 0.0f);
  refreshHz = std::clamp(refreshHz, 15, 360);
  readHz = std::clamp(readHz, 10, 500);
  if (menuVirtualKey <= 0 || menuVirtualKey > 0xFE) menuVirtualKey = 0x2D;
  aim.clamp();
  for (Color* c : {&boxColor, &skeletonColor, &nameColor, &distanceColor, &healthFullColor, &healthLowColor})
    clampColor(*c);
}

bool Config::load(const std::filesystem::path& path, Config& out, std::string& error) {
  error.clear();
  out = Config{};
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) return true;  // first run: defaults

  std::ifstream f(path, std::ios::binary);
  if (!f) {
    error = "cannot open " + path.string();
    return false;
  }
  json j = json::parse(f, nullptr, /*allow_exceptions=*/false);
  if (j.is_discarded() || !j.is_object()) {
    error = "invalid JSON in " + path.string();
    return false;
  }

  get(j, "showBox", out.showBox);
  get(j, "showSkeleton", out.showSkeleton);
  get(j, "showHealthBar", out.showHealthBar);
  get(j, "showName", out.showName);
  get(j, "showDistance", out.showDistance);
  get(j, "showJointLabels", out.showJointLabels);
  get(j, "enemiesOnly", out.enemiesOnly);
  get(j, "showLocalPlayer", out.showLocalPlayer);
  getColor(j, "boxColor", out.boxColor);
  getColor(j, "skeletonColor", out.skeletonColor);
  getColor(j, "nameColor", out.nameColor);
  getColor(j, "distanceColor", out.distanceColor);
  getColor(j, "healthFullColor", out.healthFullColor);
  getColor(j, "healthLowColor", out.healthLowColor);
  get(j, "lineThickness", out.lineThickness);
  get(j, "boxWidthRatio", out.boxWidthRatio);
  get(j, "boxTopPadding", out.boxTopPadding);
  get(j, "fallbackHeight", out.fallbackHeight);
  get(j, "maxDistanceMeters", out.maxDistanceMeters);
  get(j, "refreshHz", out.refreshHz);
  get(j, "readHz", out.readHz);
  get(j, "showStats", out.showStats);
  get(j, "onlyWhenGameFocused", out.onlyWhenGameFocused);
  get(j, "menuVirtualKey", out.menuVirtualKey);
  if (auto a = j.find("aim"); a != j.end() && a->is_object()) loadAim(*a, out.aim);
  out.clamp();
  return true;
}

bool Config::save(const std::filesystem::path& path, std::string& error) const {
  error.clear();
  json j;
  j["showBox"] = showBox;
  j["showSkeleton"] = showSkeleton;
  j["showHealthBar"] = showHealthBar;
  j["showName"] = showName;
  j["showDistance"] = showDistance;
  j["showJointLabels"] = showJointLabels;
  j["enemiesOnly"] = enemiesOnly;
  j["showLocalPlayer"] = showLocalPlayer;
  j["boxColor"] = boxColor;
  j["skeletonColor"] = skeletonColor;
  j["nameColor"] = nameColor;
  j["distanceColor"] = distanceColor;
  j["healthFullColor"] = healthFullColor;
  j["healthLowColor"] = healthLowColor;
  j["lineThickness"] = lineThickness;
  j["boxWidthRatio"] = boxWidthRatio;
  j["boxTopPadding"] = boxTopPadding;
  j["fallbackHeight"] = fallbackHeight;
  j["maxDistanceMeters"] = maxDistanceMeters;
  j["refreshHz"] = refreshHz;
  j["readHz"] = readHz;
  j["showStats"] = showStats;
  j["onlyWhenGameFocused"] = onlyWhenGameFocused;
  j["menuVirtualKey"] = menuVirtualKey;
  j["aim"] = aimToJson(aim);

  std::error_code ec;
  if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);

  // Write to a temp file then rename so a crash never leaves a truncated config.
  std::filesystem::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) {
      error = "cannot write " + tmp.string();
      return false;
    }
    f << j.dump(2) << '\n';
    if (!f) {
      error = "write failed for " + tmp.string();
      return false;
    }
  }
  std::filesystem::rename(tmp, path, ec);
  if (ec) {
    error = "rename failed: " + ec.message();
    return false;
  }
  return true;
}

}  // namespace cs2wall
