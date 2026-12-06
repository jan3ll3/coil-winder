#include "settings.h"

#include <EEPROM.h>
#include <math.h>
#include <stddef.h>

namespace {

constexpr uint32_t SETTINGS_MAGIC = 0x434F494CUL;  // "COIL"
constexpr uint16_t SETTINGS_VERSION = 7;
constexpr uint16_t LEGACY_SETTINGS_VERSION = 6;

struct StoredSettings {
  uint32_t magic;
  uint16_t version;
  Settings value;
  uint16_t checksum;
};

struct SettingsV6 {
  float xStepsPerMm;
  float yStepsPerRev;
  float xMaxMm;
  float traversePitchMm;
  float pitchTrimPercent;
  float edgeDwellTurns;
  float maxRpm;
  float rampRpmPerSecond;
  uint32_t targetTurns;
  bool reverseX;
  bool reverseY;
  bool setupComplete;
};

struct StoredSettingsV6 {
  uint32_t magic;
  uint16_t version;
  SettingsV6 value;
  uint16_t checksum;
};

uint16_t checksum(const uint8_t *data, size_t length) {
  uint16_t crc = 0xFFFF;
  while (length--) {
    crc ^= static_cast<uint16_t>(*data++) << 8;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021)
                           : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

bool sane(const Settings &s) {
  return isfinite(s.xStepsPerMm) && s.xStepsPerMm >= 1.0f && s.xStepsPerMm <= 5000.0f &&
         isfinite(s.yStepsPerRev) && s.yStepsPerRev >= 1.0f && s.yStepsPerRev <= 100000.0f &&
         isfinite(s.xMaxMm) && s.xMaxMm >= 0.5f && s.xMaxMm <= 1000.0f &&
         isfinite(s.coilWidthMm) && s.coilWidthMm >= 0.5f && s.coilWidthMm <= 1000.0f &&
         isfinite(s.traversePitchMm) && s.traversePitchMm >= 0.001f && s.traversePitchMm <= 10.0f &&
         isfinite(s.pitchTrimPercent) && s.pitchTrimPercent >= -25.0f && s.pitchTrimPercent <= 25.0f &&
         isfinite(s.edgeDwellTurns) && s.edgeDwellTurns >= 0.0f && s.edgeDwellTurns <= 25.0f &&
         isfinite(s.maxRpm) && s.maxRpm >= 1.0f && s.maxRpm <= 5000.0f &&
         isfinite(s.rampRpmPerSecond) && s.rampRpmPerSecond >= 1.0f &&
         s.rampRpmPerSecond <= 5000.0f && s.targetTurns <= 9999999UL;
}

bool sane(const SettingsV6 &s) {
  return isfinite(s.xStepsPerMm) && s.xStepsPerMm >= 1.0f && s.xStepsPerMm <= 5000.0f &&
         isfinite(s.yStepsPerRev) && s.yStepsPerRev >= 1.0f && s.yStepsPerRev <= 100000.0f &&
         isfinite(s.xMaxMm) && s.xMaxMm >= 0.5f && s.xMaxMm <= 1000.0f &&
         isfinite(s.traversePitchMm) && s.traversePitchMm >= 0.001f && s.traversePitchMm <= 10.0f &&
         isfinite(s.pitchTrimPercent) && s.pitchTrimPercent >= -25.0f && s.pitchTrimPercent <= 25.0f &&
         isfinite(s.edgeDwellTurns) && s.edgeDwellTurns >= 0.0f && s.edgeDwellTurns <= 25.0f &&
         isfinite(s.maxRpm) && s.maxRpm >= 1.0f && s.maxRpm <= 5000.0f &&
         isfinite(s.rampRpmPerSecond) && s.rampRpmPerSecond >= 1.0f &&
         s.rampRpmPerSecond <= 5000.0f && s.targetTurns <= 9999999UL;
}

}  // namespace

Settings defaultSettings() {
  Settings s{};
  s.xStepsPerMm = 1600.0f;        // Measured: 200 step motor, effective 1/8 microstep, 1 mm lead.
  s.yStepsPerRev = 3200.0f;       // 200 step motor at 16x microstepping.
  s.xMaxMm = 100.0f;
  s.coilWidthMm = 10.0f;
  s.traversePitchMm = 0.25f;
  s.pitchTrimPercent = 0.0f;
  s.edgeDwellTurns = 0.0f;
  s.maxRpm = 300.0f;
  s.rampRpmPerSecond = 120.0f;
  s.targetTurns = 100;
  s.reverseX = false;
  s.reverseY = false;
  s.setupComplete = false;
  return s;
}

bool loadSettings(Settings &settings) {
  StoredSettings stored{};
  EEPROM.get(0, stored);
  const uint16_t expected = checksum(reinterpret_cast<const uint8_t *>(&stored),
                                     offsetof(StoredSettings, checksum));
  if (stored.magic == SETTINGS_MAGIC && stored.version == SETTINGS_VERSION &&
      stored.checksum == expected && sane(stored.value)) {
    settings = stored.value;
    return true;
  }

  StoredSettingsV6 legacy{};
  EEPROM.get(0, legacy);
  const uint16_t legacyExpected = checksum(reinterpret_cast<const uint8_t *>(&legacy),
                                            offsetof(StoredSettingsV6, checksum));
  if (legacy.magic == SETTINGS_MAGIC && legacy.version == LEGACY_SETTINGS_VERSION &&
      legacy.checksum == legacyExpected && sane(legacy.value)) {
    settings = defaultSettings();
    settings.xStepsPerMm = legacy.value.xStepsPerMm;
    settings.yStepsPerRev = legacy.value.yStepsPerRev;
    settings.xMaxMm = legacy.value.xMaxMm;
    settings.coilWidthMm = min(10.0f, legacy.value.xMaxMm);
    settings.traversePitchMm = legacy.value.traversePitchMm;
    settings.pitchTrimPercent = legacy.value.pitchTrimPercent;
    settings.edgeDwellTurns = legacy.value.edgeDwellTurns;
    settings.maxRpm = legacy.value.maxRpm;
    settings.rampRpmPerSecond = legacy.value.rampRpmPerSecond;
    settings.targetTurns = legacy.value.targetTurns;
    settings.reverseX = legacy.value.reverseX;
    settings.reverseY = legacy.value.reverseY;
    settings.setupComplete = legacy.value.setupComplete;
    saveSettings(settings);
    return true;
  }

  settings = defaultSettings();
  return false;
}

void saveSettings(const Settings &settings) {
  StoredSettings stored{};
  stored.magic = SETTINGS_MAGIC;
  stored.version = SETTINGS_VERSION;
  stored.value = settings;
  stored.checksum = checksum(reinterpret_cast<const uint8_t *>(&stored),
                             offsetof(StoredSettings, checksum));
  EEPROM.put(0, stored);
}

void factoryResetSettings(Settings &settings) {
  settings = defaultSettings();
  saveSettings(settings);
}
