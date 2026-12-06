#pragma once

#include <Arduino.h>

struct Settings {
  float xStepsPerMm;
  float yStepsPerRev;
  float xMaxMm;       // Calibrated mechanical travel.
  float coilWidthMm;  // Saved job traverse width.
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

Settings defaultSettings();
bool loadSettings(Settings &settings);
void saveSettings(const Settings &settings);
void factoryResetSettings(Settings &settings);
