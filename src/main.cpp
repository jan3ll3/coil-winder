#include <Arduino.h>
#include <U8g2lib.h>
#include <math.h>
#include <stdio.h>

#include "hardware.h"
#include "motion.h"
#include "settings.h"

namespace {

U8G2_ST7920_128X64_F_SW_SPI display(U8G2_R0, Hardware::LCD_CLOCK,
                                    Hardware::LCD_DATA, Hardware::LCD_CS);

Settings settings;

struct JobDraft {
  uint32_t targetTurns;
  float coilWidthMm;
  float pitchMm;
  float pitchTrimPercent;
  float edgeDwellTurns;
  float maxRpm;
  float rampRpmPerSecond;
};

JobDraft jobDraft{};

enum class Screen : uint8_t {
  ACTIVE,
  MENU,
  EDIT,
  JOG,
  BABY_STEP,
  GEOMETRY,
  WIZARD,
  NEW_JOB,
  MESSAGE
};
enum class WizardStep : uint8_t {
  INTRO,
  X_DIRECTION,
  X_MINIMUM,
  X_MAXIMUM,
  Y_DIRECTION,
  Y_CALIBRATION,
  COMPLETE
};
enum class JobStep : uint8_t {
  TARGET,
  COIL_WIDTH,
  PITCH,
  PITCH_TRIM,
  EDGE_DWELL,
  MAX_RPM,
  RAMP,
  SUMMARY
};
enum class MenuPage : uint8_t { MAIN, PREPARE, CONFIGURATION };
enum class EditField : uint8_t { NONE, X_STEPS, Y_STEPS };

Screen screen = Screen::ACTIVE;
WizardStep wizardStep = WizardStep::INTRO;
JobStep jobStep = JobStep::TARGET;
MenuPage menuPage = MenuPage::MAIN;
EditField editField = EditField::NONE;
uint8_t menuIndex = 0;
float requestedRpm = 0.0f;
float actualRpm = 0.0f;
bool targetCompleted = false;
bool traverseEnabled = true;
int32_t xBabyOffsetSteps = 0;
uint32_t targetEditPlace = 10000UL;

bool buttonStablePressed = false;
bool buttonLastRawPressed = false;
bool buttonPressWasMoving = false;
bool longPressHandled = false;
bool wizardIgnoreRelease = false;
bool jobIgnoreRelease = false;
uint32_t buttonChangedAt = 0;
uint32_t buttonPressedAt = 0;
uint32_t lastMotionUpdate = 0;
uint32_t lastDisplayUpdate = 0;
uint32_t messageUntil = 0;
uint32_t wizardWarningUntil = 0;
char messageText[26] = "";

constexpr uint16_t BUTTON_DEBOUNCE_MS = 25;
constexpr uint16_t LONG_PRESS_MS = 750;
constexpr uint16_t DISPLAY_PERIOD_MS = 150;
constexpr float SPEED_DETENT_RPM = 5.0f;
constexpr float WIZARD_MAX_RPM = 30.0f;
constexpr float WIZARD_X_TEST_MM = 10.0f;
constexpr float BABY_STEP_X_MM = 0.05f;
constexpr float BABY_STEP_LIMIT_MM = 5.0f;
constexpr uint32_t TARGET_EDIT_FIRST_PLACE = 10000UL;
constexpr uint32_t TARGET_TURNS_MAX = 9999999UL;

uint8_t menuCount() {
  switch (menuPage) {
    case MenuPage::MAIN: return 5;
    case MenuPage::PREPARE: return 7;
    case MenuPage::CONFIGURATION: return 7;
  }
  return 0;
}

const char *menuTitle() {
  switch (menuPage) {
    case MenuPage::MAIN: return "MAIN MENU";
    case MenuPage::PREPARE: return "PREPARE / MOVE";
    case MenuPage::CONFIGURATION: return "CONFIGURATION";
  }
  return "MENU";
}

const char *menuLabel(uint8_t index) {
  if (menuPage == MenuPage::MAIN) {
    static const char *const labels[] = {
        "Back", "New winding job", "Run saved job", "Prepare / Move >", "Configuration >"};
    return index < 5 ? labels[index] : "";
  }
  if (menuPage == MenuPage::PREPARE) {
    static const char *const labels[] = {
        "Back", "Move X", "Set X home", "Baby step X", "",
        "Reset wind count", "Job geometry"};
    if (index == 4) return traverseEnabled ? "Traverse: ON" : "Traverse: OFF";
    return index < 7 ? labels[index] : "";
  }
  static const char *const labels[] = {
      "Back", "Setup wizard", "X steps/mm", "Y steps/rev",
      "Reverse X", "Reverse Y", "Factory defaults"};
  return index < 7 ? labels[index] : "";
}

const char *editLabel() {
  switch (editField) {
    case EditField::X_STEPS: return "X steps/mm";
    case EditField::Y_STEPS: return "Y steps/rev";
    default: return "";
  }
}

float clampFloat(float value, float low, float high) {
  if (value < low) return low;
  if (value > high) return high;
  return value;
}

float hardwareMaxRpm() {
  return (static_cast<float>(Hardware::MAX_STEP_RATE) * 60.0f) / settings.yStepsPerRev;
}

float allowedMaxRpm() {
  return min(settings.maxRpm, hardwareMaxRpm());
}

float effectivePitchMm() {
  return settings.traversePitchMm * (1.0f + settings.pitchTrimPercent / 100.0f);
}

float calculatedTurnsPerLayer() {
  const float pitch = effectivePitchMm();
  if (pitch <= 0.0f) return 0.0f;
  return settings.coilWidthMm / pitch + settings.edgeDwellTurns;
}

void applyXBoundsToMotion() {
  const float safeWidthMm = min(settings.coilWidthMm, settings.xMaxMm);
  const int32_t widthSteps = static_cast<int32_t>(safeWidthMm * settings.xStepsPerMm + 0.5f);
  motionSetXBounds(xBabyOffsetSteps,
                   xBabyOffsetSteps + (widthSteps > 1 ? widthSteps : 1));
}

void applySettingsToMotion() {
  motionSetCalibration(settings.yStepsPerRev, settings.reverseX, settings.reverseY);
  motionSetEdgeDwell(settings.edgeDwellTurns, settings.yStepsPerRev);
  applyXBoundsToMotion();
  motionSetTargetTurns(settings.targetTurns, settings.yStepsPerRev);
}

void showMessage(const char *text, uint16_t durationMs = 1300) {
  strncpy(messageText, text, sizeof(messageText) - 1);
  messageText[sizeof(messageText) - 1] = '\0';
  screen = Screen::MESSAGE;
  messageUntil = millis() + durationMs;
}

void stopNow() {
  requestedRpm = 0.0f;
  actualRpm = 0.0f;
  motionImmediateStop();
}

void beep(uint16_t milliseconds = 35) {
  digitalWrite(Hardware::BEEPER, HIGH);
  delay(milliseconds);
  digitalWrite(Hardware::BEEPER, LOW);
}

void jogXFromEncoder(int16_t delta) {
  const int32_t calculatedSteps = static_cast<int32_t>(settings.xStepsPerMm * 0.10f + 0.5f);
  const int32_t stepsPerDetent = calculatedSteps > 1 ? calculatedSteps : 1;
  const uint32_t jogRate = static_cast<uint32_t>(min(12000.0f, settings.xStepsPerMm * 5.0f));
  motionJogX(static_cast<int32_t>(delta) * stepsPerDetent, jogRate > 100 ? jogRate : 100);
}

void babyStepXFromEncoder(int16_t delta) {
  const int32_t calculatedSteps = static_cast<int32_t>(settings.xStepsPerMm * BABY_STEP_X_MM + 0.5f);
  const int32_t stepsPerDetent = calculatedSteps > 1 ? calculatedSteps : 1;
  const int32_t limitSteps = static_cast<int32_t>(settings.xStepsPerMm * BABY_STEP_LIMIT_MM + 0.5f);
  int32_t desiredOffset = xBabyOffsetSteps + static_cast<int32_t>(delta) * stepsPerDetent;
  if (desiredOffset > limitSteps) desiredOffset = limitSteps;
  if (desiredOffset < -limitSteps) desiredOffset = -limitSteps;
  const int32_t acceptedSteps = desiredOffset - xBabyOffsetSteps;
  if (!acceptedSteps) return;

  const uint32_t jogRate = static_cast<uint32_t>(min(12000.0f, settings.xStepsPerMm * 5.0f));
  motionBabyStepX(acceptedSteps, jogRate > 100 ? jogRate : 100);
  xBabyOffsetSteps = desiredOffset;
}

void jogXDirectionTest(int16_t delta) {
  const int8_t direction = delta > 0 ? 1 : -1;
  const int32_t steps = static_cast<int32_t>(settings.xStepsPerMm * WIZARD_X_TEST_MM + 0.5f);
  const uint32_t jogRate = static_cast<uint32_t>(min(12000.0f, settings.xStepsPerMm * 5.0f));
  motionJogX(static_cast<int32_t>(direction) * steps, jogRate > 100 ? jogRate : 100);
}

void beginWizard() {
  stopNow();
  motionCancelJog();
  motionSetXReferenced(false);
  settings.setupComplete = false;
  saveSettings(settings);
  wizardStep = WizardStep::INTRO;
  wizardIgnoreRelease = true;
  screen = Screen::WIZARD;
}

void beginNewJob() {
  stopNow();
  jobDraft.targetTurns = settings.targetTurns;
  jobDraft.coilWidthMm = min(settings.coilWidthMm, settings.xMaxMm);
  jobDraft.pitchMm = settings.traversePitchMm;
  jobDraft.pitchTrimPercent = settings.pitchTrimPercent;
  jobDraft.edgeDwellTurns = settings.edgeDwellTurns;
  jobDraft.maxRpm = settings.maxRpm;
  jobDraft.rampRpmPerSecond = settings.rampRpmPerSecond;
  jobStep = JobStep::TARGET;
  targetEditPlace = TARGET_EDIT_FIRST_PLACE;
  jobIgnoreRelease = true;
  screen = Screen::NEW_JOB;
}

float jobEffectivePitchMm() {
  return jobDraft.pitchMm * (1.0f + jobDraft.pitchTrimPercent / 100.0f);
}

uint32_t adjustTargetTurns(uint32_t current, int16_t delta) {
  int64_t value = static_cast<int64_t>(current) +
                  static_cast<int64_t>(delta) * targetEditPlace;
  if (value < 0) value = 0;
  if (value > TARGET_TURNS_MAX) value = TARGET_TURNS_MAX;
  return static_cast<uint32_t>(value);
}

bool advanceTargetEditPlace() {
  if (targetEditPlace <= 1UL) return false;
  targetEditPlace /= 10UL;
  return true;
}

void handleJobEncoder(int16_t delta) {
  if (!delta) return;
  switch (jobStep) {
    case JobStep::TARGET: {
      jobDraft.targetTurns = adjustTargetTurns(jobDraft.targetTurns, delta);
      break;
    }
    case JobStep::COIL_WIDTH:
      jobDraft.coilWidthMm = clampFloat(jobDraft.coilWidthMm + delta * 0.1f,
                                        0.5f, settings.xMaxMm);
      break;
    case JobStep::PITCH:
      jobDraft.pitchMm = clampFloat(jobDraft.pitchMm + delta * 0.01f, 0.001f, 10.0f);
      break;
    case JobStep::PITCH_TRIM:
      jobDraft.pitchTrimPercent = clampFloat(jobDraft.pitchTrimPercent + delta * 0.1f, -25.0f, 25.0f);
      break;
    case JobStep::EDGE_DWELL:
      jobDraft.edgeDwellTurns = clampFloat(jobDraft.edgeDwellTurns + delta * 0.1f, 0.0f, 25.0f);
      break;
    case JobStep::MAX_RPM:
      jobDraft.maxRpm = clampFloat(jobDraft.maxRpm + delta * 5.0f, 1.0f, 5000.0f);
      break;
    case JobStep::RAMP:
      jobDraft.rampRpmPerSecond = clampFloat(jobDraft.rampRpmPerSecond + delta * 10.0f, 1.0f, 5000.0f);
      break;
    case JobStep::SUMMARY:
      break;
  }
}

void saveNewJob() {
  stopNow();
  settings.targetTurns = jobDraft.targetTurns;
  settings.coilWidthMm = jobDraft.coilWidthMm;
  settings.traversePitchMm = jobDraft.pitchMm;
  settings.pitchTrimPercent = jobDraft.pitchTrimPercent;
  settings.edgeDwellTurns = jobDraft.edgeDwellTurns;
  settings.maxRpm = jobDraft.maxRpm;
  settings.rampRpmPerSecond = jobDraft.rampRpmPerSecond;
  saveSettings(settings);
  applySettingsToMotion();
  motionBypassTarget();
  menuPage = MenuPage::MAIN;
  menuIndex = 2;
  showMessage("Saved. Select Run");
}

void runSavedJob() {
  stopNow();
  // Traverse disable is only a temporary alignment aid. Every started job
  // deliberately returns to normal synchronized winding.
  traverseEnabled = true;
  const MotionSnapshot snapshot = motionSnapshot();
  if (!snapshot.xReferenced) {
    showMessage("Set X home first");
    return;
  }
  if (settings.targetTurns == 0) {
    showMessage("Target must be > 0");
    return;
  }
  if (settings.coilWidthMm < 0.5f || settings.coilWidthMm > settings.xMaxMm) {
    showMessage("Check coil width");
    return;
  }
  applySettingsToMotion();
  motionResetWindCount();
  targetCompleted = false;
  screen = Screen::ACTIVE;
  beep(60);
}

void advanceNewJob() {
  if (jobStep == JobStep::TARGET && advanceTargetEditPlace()) return;
  if (jobStep == JobStep::SUMMARY) {
    saveNewJob();
  } else {
    jobStep = static_cast<JobStep>(static_cast<uint8_t>(jobStep) + 1U);
  }
}

void setWizardStep(WizardStep step) {
  stopNow();
  motionCancelJog();
  motionCancelYJog();
  wizardStep = step;
  wizardWarningUntil = 0;
  if (step == WizardStep::Y_DIRECTION || step == WizardStep::Y_CALIBRATION) {
    motionResetWindCount();
    motionBypassTarget();
  }
}

void handleActiveEncoder(int16_t delta) {
  if (!delta) return;
  if (targetCompleted) {
    motionBypassTarget();
    targetCompleted = false;
  }
  requestedRpm += static_cast<float>(delta) * SPEED_DETENT_RPM;
  requestedRpm = clampFloat(requestedRpm, -allowedMaxRpm(), allowedMaxRpm());
  if (fabs(requestedRpm) < SPEED_DETENT_RPM * 0.5f) requestedRpm = 0.0f;
}

void handleMenuEncoder(int16_t delta) {
  int16_t item = static_cast<int16_t>(menuIndex) + delta;
  const int16_t count = menuCount();
  while (item < 0) item += count;
  while (item >= count) item -= count;
  menuIndex = static_cast<uint8_t>(item);
}

void handleEditEncoder(int16_t delta) {
  if (!delta) return;
  switch (editField) {
    case EditField::X_STEPS:
      settings.xStepsPerMm = clampFloat(settings.xStepsPerMm + delta * 0.1f, 1.0f, 5000.0f);
      break;
    case EditField::Y_STEPS:
      settings.yStepsPerRev = clampFloat(settings.yStepsPerRev + delta, 1.0f, 100000.0f);
      break;
    default:
      break;
  }
}

void activateMenuItem() {
  if (menuPage == MenuPage::MAIN) {
    switch (menuIndex) {
      case 0: screen = Screen::ACTIVE; break;
      case 1: beginNewJob(); break;
      case 2: runSavedJob(); break;
      case 3:
        menuPage = MenuPage::PREPARE;
        menuIndex = 0;
        break;
      case 4:
        menuPage = MenuPage::CONFIGURATION;
        menuIndex = 0;
        break;
    }
    return;
  }

  if (menuPage == MenuPage::PREPARE) {
    switch (menuIndex) {
      case 0:
        menuPage = MenuPage::MAIN;
        menuIndex = 0;
        break;
      case 1:
        screen = Screen::JOG;
        break;
      case 2:
        motionZeroX();
        xBabyOffsetSteps = 0;
        applyXBoundsToMotion();
        showMessage("X home set; job kept");
        break;
      case 3:
        screen = Screen::BABY_STEP;
        break;
      case 4:
        traverseEnabled = !traverseEnabled;
        showMessage(traverseEnabled ? "Traverse enabled" : "Traverse disabled");
        break;
      case 5:
        motionResetWindCount();
        targetCompleted = false;
        showMessage("Wind count reset");
        break;
      case 6:
        screen = Screen::GEOMETRY;
        break;
    }
    return;
  }

  switch (menuIndex) {
    case 0:
      menuPage = MenuPage::MAIN;
      menuIndex = 0;
      break;
    case 1:
      beginWizard();
      break;
    case 2:
      editField = EditField::X_STEPS;
      screen = Screen::EDIT;
      break;
    case 3:
      editField = EditField::Y_STEPS;
      screen = Screen::EDIT;
      break;
    case 4:
      settings.reverseX = !settings.reverseX;
      saveSettings(settings);
      applySettingsToMotion();
      motionBypassTarget();
      showMessage(settings.reverseX ? "X direction reversed" : "X direction normal");
      break;
    case 5:
      settings.reverseY = !settings.reverseY;
      saveSettings(settings);
      applySettingsToMotion();
      motionBypassTarget();
      showMessage(settings.reverseY ? "Y direction reversed" : "Y direction normal");
      break;
    case 6:
      factoryResetSettings(settings);
      applySettingsToMotion();
      beginWizard();
      break;
  }
}

void finishEditing() {
  saveSettings(settings);
  applySettingsToMotion();
  motionBypassTarget();
  requestedRpm = clampFloat(requestedRpm, -allowedMaxRpm(), allowedMaxRpm());
  editField = EditField::NONE;
  screen = Screen::MENU;
}

void handleEncoder(int16_t delta) {
  if (!delta) return;
  switch (screen) {
    case Screen::ACTIVE:
      handleActiveEncoder(delta);
      break;
    case Screen::MENU:
      handleMenuEncoder(delta);
      break;
    case Screen::EDIT:
      handleEditEncoder(delta);
      break;
    case Screen::JOG: {
      jogXFromEncoder(delta);
      break;
    }
    case Screen::BABY_STEP:
      babyStepXFromEncoder(delta);
      break;
    case Screen::GEOMETRY:
      break;
    case Screen::WIZARD:
      if (wizardStep == WizardStep::X_DIRECTION) {
        jogXDirectionTest(delta);
      } else if (wizardStep == WizardStep::X_MINIMUM || wizardStep == WizardStep::X_MAXIMUM) {
        jogXFromEncoder(delta);
      } else if (wizardStep == WizardStep::Y_DIRECTION) {
        requestedRpm = clampFloat(requestedRpm + delta * SPEED_DETENT_RPM,
                                  -WIZARD_MAX_RPM, WIZARD_MAX_RPM);
        if (fabs(requestedRpm) < SPEED_DETENT_RPM * 0.5f) requestedRpm = 0.0f;
      } else if (wizardStep == WizardStep::Y_CALIBRATION) {
        const int8_t direction = delta > 0 ? 1 : -1;
        const int32_t oneTurnSteps = static_cast<int32_t>(settings.yStepsPerRev + 0.5f);
        const uint32_t testRate = static_cast<uint32_t>(
            max(200.0f, min(1200.0f, settings.yStepsPerRev * 0.5f)));
        motionJogY(static_cast<int32_t>(direction) * oneTurnSteps, testRate);
      }
      break;
    case Screen::NEW_JOB:
      handleJobEncoder(delta);
      break;
    case Screen::MESSAGE:
      break;
  }
}

void onButtonPressed() {
  buttonPressWasMoving = fabs(requestedRpm) > 0.01f || fabs(actualRpm) > 0.01f;
  longPressHandled = false;
  buttonPressedAt = millis();

  if (screen == Screen::ACTIVE) {
    stopNow();
  } else if (screen == Screen::JOG) {
    motionCancelJog();
    screen = Screen::MENU;
  } else if (screen == Screen::BABY_STEP) {
    motionCancelJog();
    screen = Screen::MENU;
  } else if (screen == Screen::GEOMETRY) {
    screen = Screen::MENU;
  } else if (screen == Screen::WIZARD) {
    if (wizardStep == WizardStep::Y_DIRECTION || wizardStep == WizardStep::Y_CALIBRATION) {
      stopNow();
      motionCancelYJog();
    } else {
      motionCancelJog();
    }
  } else if (screen == Screen::NEW_JOB) {
    stopNow();
  } else if (screen == Screen::MENU) {
    activateMenuItem();
  } else if (screen == Screen::EDIT) {
    finishEditing();
  } else if (screen == Screen::MESSAGE) {
    screen = Screen::MENU;
  }
}

void onButtonReleased() {
  if (screen == Screen::NEW_JOB) {
    if (longPressHandled) return;
    if (jobIgnoreRelease) {
      jobIgnoreRelease = false;
      return;
    }
    advanceNewJob();
    return;
  }

  if (screen != Screen::WIZARD || longPressHandled) return;
  if (wizardIgnoreRelease) {
    wizardIgnoreRelease = false;
    return;
  }

  switch (wizardStep) {
    case WizardStep::INTRO:
      setWizardStep(WizardStep::X_DIRECTION);
      break;
    case WizardStep::X_DIRECTION:
      settings.reverseX = !settings.reverseX;
      motionSetCalibration(settings.yStepsPerRev, settings.reverseX, settings.reverseY);
      saveSettings(settings);
      beep();
      break;
    case WizardStep::X_MINIMUM:
      motionZeroX();
      setWizardStep(WizardStep::X_MAXIMUM);
      beep();
      break;
    case WizardStep::X_MAXIMUM: {
      const MotionSnapshot snapshot = motionSnapshot();
      const float positionMm = snapshot.xPositionSteps / settings.xStepsPerMm;
      if (positionMm < 0.5f) {
        wizardWarningUntil = millis() + 1500;
        beep(100);
      } else {
        settings.xMaxMm = positionMm;
        if (settings.coilWidthMm > settings.xMaxMm) {
          settings.coilWidthMm = settings.xMaxMm;
        }
        saveSettings(settings);
        applySettingsToMotion();
        motionSetXReferenced(true);
        setWizardStep(WizardStep::Y_DIRECTION);
        beep();
      }
      break;
    }
    case WizardStep::Y_DIRECTION:
      settings.reverseY = !settings.reverseY;
      motionSetCalibration(settings.yStepsPerRev, settings.reverseX, settings.reverseY);
      motionBypassTarget();
      saveSettings(settings);
      beep();
      break;
    case WizardStep::Y_CALIBRATION:
      settings.yStepsPerRev = settings.yStepsPerRev > 2400.0f ? 1600.0f : 3200.0f;
      motionSetCalibration(settings.yStepsPerRev, settings.reverseX, settings.reverseY);
      motionResetWindCount();
      motionBypassTarget();
      saveSettings(settings);
      beep();
      break;
    case WizardStep::COMPLETE:
      settings.setupComplete = true;
      saveSettings(settings);
      applySettingsToMotion();
      motionResetWindCount();
      motionBypassTarget();
      motionSetXReferenced(false);
      targetCompleted = false;
      screen = Screen::ACTIVE;
      beep(60);
      break;
  }
}

void updateButton() {
  const bool rawPressed = digitalRead(Hardware::ENCODER_BUTTON) == LOW;
  const uint32_t now = millis();
  if (rawPressed != buttonLastRawPressed) {
    buttonLastRawPressed = rawPressed;
    buttonChangedAt = now;
  }
  if (rawPressed != buttonStablePressed && now - buttonChangedAt >= BUTTON_DEBOUNCE_MS) {
    buttonStablePressed = rawPressed;
    if (buttonStablePressed) {
      onButtonPressed();
    } else {
      onButtonReleased();
    }
  }

  if (screen == Screen::ACTIVE && buttonStablePressed && !buttonPressWasMoving &&
      !longPressHandled && now - buttonPressedAt >= LONG_PRESS_MS) {
    longPressHandled = true;
    menuPage = MenuPage::MAIN;
    menuIndex = 0;
    screen = Screen::MENU;
  }

  if (screen == Screen::WIZARD && buttonStablePressed && !longPressHandled &&
      now - buttonPressedAt >= LONG_PRESS_MS) {
    if (wizardStep == WizardStep::X_DIRECTION) {
      longPressHandled = true;
      setWizardStep(WizardStep::X_MINIMUM);
    } else if (wizardStep == WizardStep::Y_DIRECTION) {
      longPressHandled = true;
      setWizardStep(WizardStep::Y_CALIBRATION);
    } else if (wizardStep == WizardStep::Y_CALIBRATION) {
      longPressHandled = true;
      setWizardStep(WizardStep::COMPLETE);
    }
  }

  if (screen == Screen::NEW_JOB && buttonStablePressed && !longPressHandled &&
      now - buttonPressedAt >= LONG_PRESS_MS) {
    longPressHandled = true;
    stopNow();
    screen = Screen::MENU;
  }
}

void updateMotion() {
  const uint32_t now = millis();
  if (now - lastMotionUpdate < 10) return;
  const float elapsed = (now - lastMotionUpdate) / 1000.0f;
  lastMotionUpdate = now;

  if (motionConsumeRawStop()) {
    requestedRpm = 0.0f;
    actualRpm = 0.0f;
  }

  if (motionConsumeTargetHit()) {
    requestedRpm = 0.0f;
    actualRpm = 0.0f;
    targetCompleted = true;
    beep(80);
  }

  const bool wizardYTest = screen == Screen::WIZARD && wizardStep == WizardStep::Y_DIRECTION;
  if (screen != Screen::ACTIVE && !wizardYTest) return;

  float desired = requestedRpm;
  const MotionSnapshot snapshot = motionSnapshot();
  if (!wizardYTest && snapshot.targetArmed && settings.targetTurns > 0 && !targetCompleted) {
    const float turns = fabs(snapshot.spindleSteps / settings.yStepsPerRev);
    const float remaining = settings.targetTurns - turns;
    if (remaining > 0.0f) {
      // v^2 = 2ad. Convert RPM/sec and revolutions into an allowed RPM.
      const float allowed = sqrtf(2.0f * (settings.rampRpmPerSecond / 60.0f) * remaining) * 60.0f;
      if (fabs(desired) > allowed) desired = desired < 0.0f ? -allowed : allowed;
    }
  }

  const float change = settings.rampRpmPerSecond * elapsed;
  if (actualRpm < desired) actualRpm = min(desired, actualRpm + change);
  if (actualRpm > desired) actualRpm = max(desired, actualRpm - change);

  const float spindleRate = actualRpm * settings.yStepsPerRev / 60.0f;
  float traverseRate = 0.0f;
  if (!wizardYTest && traverseEnabled && snapshot.xReferenced && settings.coilWidthMm >= 0.5f &&
      settings.coilWidthMm <= settings.xMaxMm) {
    traverseRate = fabs(actualRpm) * effectivePitchMm() * settings.xStepsPerMm / 60.0f;
  }
  motionSetSynchronizedRates(spindleRate, traverseRate);
}

void drawFloat(float value, uint8_t decimals, char *buffer, size_t length) {
  dtostrf(value, 1, decimals, buffer);
  buffer[length - 1] = '\0';
}

void drawActive() {
  const MotionSnapshot snapshot = motionSnapshot();
  const float turns = snapshot.spindleSteps / settings.yStepsPerRev;
  const float xMm = snapshot.xPositionSteps / settings.xStepsPerMm;
  char value[18];
  char requested[18];
  char line[24];

  display.setFont(u8g2_font_6x12_tf);
  const char *status = targetCompleted ? "TARGET COMPLETE" :
                       (snapshot.targetArmed ? "WINDING JOB" : "MANUAL MODE");
  display.drawStr(0, 10, status);
  display.drawHLine(0, 12, 128);

  drawFloat(actualRpm, 0, value, sizeof(value));
  drawFloat(requestedRpm, 0, requested, sizeof(requested));
  snprintf(line, sizeof(line), "RPM %s  set %s", value, requested);
  display.drawStr(0, 26, line);

  drawFloat(turns, 2, value, sizeof(value));
  if (settings.targetTurns && (snapshot.targetArmed || targetCompleted)) {
    snprintf(line, sizeof(line), "Turns %s/%lu", value, static_cast<unsigned long>(settings.targetTurns));
  } else {
    snprintf(line, sizeof(line), "Turns %s", value);
  }
  display.drawStr(0, 39, line);

  if (!traverseEnabled) {
    snprintf(line, sizeof(line), "X TRAVERSE OFF");
  } else if (snapshot.xReferenced) {
    drawFloat(xMm, 2, value, sizeof(value));
    snprintf(line, sizeof(line), "X %s mm  %c", value, snapshot.traverseDirection > 0 ? '>' : '<');
  } else {
    snprintf(line, sizeof(line), "X NOT HOMED");
  }
  display.drawStr(0, 52, line);
  display.drawStr(0, 64, "Push STOP  Hold MENU");
}

void drawMenu() {
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(0, 10, menuTitle());
  display.drawHLine(0, 12, 128);
  const int16_t selected = menuIndex;
  const int16_t count = menuCount();
  int16_t first = selected - 1;
  if (first < 0) first = 0;
  if (first > count - 4) first = count - 4;
  for (uint8_t row = 0; row < 4; ++row) {
    const int16_t index = first + row;
    const int16_t y = 25 + row * 12;
    if (index == selected) {
      display.drawBox(0, y - 10, 128, 12);
      display.setDrawColor(0);
    }
    display.drawStr(3, y, menuLabel(static_cast<uint8_t>(index)));
    if (index == selected) display.setDrawColor(1);
  }
}

void drawEdit() {
  char value[22];
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(0, 11, editLabel());
  display.drawHLine(0, 14, 128);
  display.setFont(u8g2_font_9x15B_tf);
  switch (editField) {
    case EditField::X_STEPS: drawFloat(settings.xStepsPerMm, 1, value, sizeof(value)); break;
    case EditField::Y_STEPS: drawFloat(settings.yStepsPerRev, 0, value, sizeof(value)); break;
    default: strcpy(value, "-"); break;
  }
  display.drawStr(4, 40, value);
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(0, 63, "Turn adjust  Push save");
}

void drawJog() {
  const MotionSnapshot snapshot = motionSnapshot();
  char value[18];
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(0, 11, "JOG TRAVERSE X");
  display.drawHLine(0, 14, 128);
  drawFloat(snapshot.xPositionSteps / settings.xStepsPerMm, 2, value, sizeof(value));
  display.setFont(u8g2_font_9x15B_tf);
  display.drawStr(4, 40, value);
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(75, 40, "mm");
  display.drawStr(0, 63, "Turn jog  Push return");
}

void drawBabyStep() {
  char number[18];
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(0, 11, "BABY STEP TRAVERSE X");
  display.drawHLine(0, 14, 128);
  display.drawStr(0, 27, "Offset (0.05/click)");
  drawFloat(xBabyOffsetSteps / settings.xStepsPerMm, 2, number, sizeof(number));
  display.setFont(u8g2_font_9x15B_tf);
  display.drawStr(4, 47, number);
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(76, 47, "mm");
  display.drawStr(0, 64, "Push return; job kept");
}

void drawGeometry() {
  char number[16];
  char line[24];
  const float turnsPerLayer = calculatedTurnsPerLayer();
  const float layers = turnsPerLayer > 0.0f ? settings.targetTurns / turnsPerLayer : 0.0f;

  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(0, 10, "WINDING GEOMETRY");
  display.drawHLine(0, 12, 128);

  drawFloat(settings.coilWidthMm, 2, number, sizeof(number));
  snprintf(line, sizeof(line), "Width     %s mm", number);
  display.drawStr(0, 23, line);

  drawFloat(effectivePitchMm(), 3, number, sizeof(number));
  snprintf(line, sizeof(line), "Pitch     %s mm", number);
  display.drawStr(0, 33, line);

  drawFloat(turnsPerLayer, 1, number, sizeof(number));
  snprintf(line, sizeof(line), "Turns/layer %s", number);
  display.drawStr(0, 43, line);

  drawFloat(layers, 2, number, sizeof(number));
  snprintf(line, sizeof(line), "Layers      %s", number);
  display.drawStr(0, 53, line);

  drawFloat(settings.edgeDwellTurns, 1, number, sizeof(number));
  char trim[10];
  drawFloat(settings.pitchTrimPercent, 1, trim, sizeof(trim));
  snprintf(line, sizeof(line), "Dw %s  Tr %s%%", number, trim);
  display.drawStr(0, 63, line);
}

void drawMessage() {
  display.setFont(u8g2_font_6x12_tf);
  display.drawFrame(0, 13, 128, 38);
  const int16_t width = display.getStrWidth(messageText);
  const int16_t centered = (128 - width) / 2;
  display.drawStr(centered > 3 ? centered : 3, 36, messageText);
}

void drawWizard() {
  const MotionSnapshot snapshot = motionSnapshot();
  char number[16];
  char line[24];
  display.setFont(u8g2_font_6x12_tf);

  switch (wizardStep) {
    case WizardStep::INTRO:
      display.drawStr(0, 10, "FIRST-RUN SETUP");
      display.drawHLine(0, 12, 128);
      display.drawStr(0, 27, "Put X near center.");
      display.drawStr(0, 39, "Motor power can move.");
      display.drawStr(0, 51, "Be ready to STOP.");
      display.drawStr(0, 64, "Push to begin");
      break;

    case WizardStep::X_DIRECTION:
      display.drawStr(0, 10, "1/5  X DIRECTION");
      display.drawHLine(0, 12, 128);
      display.drawStr(0, 27, "Turn: move 10.00 mm");
      display.drawStr(0, 39, "CW should move RIGHT");
      snprintf(line, sizeof(line), "Tap reverse: %s", settings.reverseX ? "YES" : "NO");
      display.drawStr(0, 51, line);
      display.drawStr(0, 64, "Hold when correct");
      break;

    case WizardStep::X_MINIMUM:
      display.drawStr(0, 10, "2/5  SET X MINIMUM");
      display.drawHLine(0, 12, 128);
      display.drawStr(0, 28, "Turn knob to move");
      display.drawStr(0, 41, "guide to LEFT edge.");
      display.drawStr(0, 64, "Push to set zero");
      break;

    case WizardStep::X_MAXIMUM:
      display.drawStr(0, 10, "3/5  SET X MAXIMUM");
      display.drawHLine(0, 12, 128);
      drawFloat(snapshot.xPositionSteps / settings.xStepsPerMm, 2, number, sizeof(number));
      snprintf(line, sizeof(line), "Position: %s mm", number);
      display.drawStr(0, 28, line);
      if (static_cast<int32_t>(millis() - wizardWarningUntil) < 0) {
        display.drawStr(0, 43, "Move at least 0.5mm");
      } else {
        display.drawStr(0, 43, "Move to RIGHT edge.");
      }
      display.drawStr(0, 64, "Push to save maximum");
      break;

    case WizardStep::Y_DIRECTION:
      display.drawStr(0, 10, "4/5  Y DIRECTION");
      display.drawHLine(0, 12, 128);
      display.drawStr(0, 27, "Turn knob: spin Y");
      display.drawStr(0, 39, "CW = forward winding");
      snprintf(line, sizeof(line), "Tap reverse: %s", settings.reverseY ? "YES" : "NO");
      display.drawStr(0, 51, line);
      display.drawStr(0, 64, "Hold when correct");
      break;

    case WizardStep::Y_CALIBRATION:
      display.drawStr(0, 10, "5/5  Y ONE-TURN TEST");
      display.drawHLine(0, 12, 128);
      drawFloat(settings.yStepsPerRev, 0, number, sizeof(number));
      snprintf(line, sizeof(line), "Steps/rev: %s", number);
      display.drawStr(0, 27, line);
      display.drawStr(0, 39, "Turn: rotate 1 rev");
      display.drawStr(0, 51, "Tap: 1600 / 3200");
      display.drawStr(0, 64, "Hold when exactly 1 rev");
      break;

    case WizardStep::COMPLETE:
      display.drawStr(0, 10, "SETUP COMPLETE");
      display.drawHLine(0, 12, 128);
      drawFloat(settings.xMaxMm, 2, number, sizeof(number));
      snprintf(line, sizeof(line), "X travel: %s mm", number);
      display.drawStr(0, 31, line);
      display.drawStr(0, 45, "Directions saved.");
      display.drawStr(0, 64, "Push to finish");
      break;
  }
}

void drawNewJob() {
  char number[16];
  char line[24];
  display.setFont(u8g2_font_6x12_tf);

  if (jobStep == JobStep::SUMMARY) {
    display.drawStr(0, 10, "NEW JOB SUMMARY");
    display.drawHLine(0, 12, 128);
    snprintf(line, sizeof(line), "Target: %lu turns", static_cast<unsigned long>(jobDraft.targetTurns));
    display.drawStr(0, 23, line);
    drawFloat(jobDraft.coilWidthMm, 1, number, sizeof(number));
    snprintf(line, sizeof(line), "Coil width: %s mm", number);
    display.drawStr(0, 33, line);
    drawFloat(jobEffectivePitchMm(), 3, number, sizeof(number));
    snprintf(line, sizeof(line), "Pitch: %s mm/rev", number);
    display.drawStr(0, 43, line);
    drawFloat(jobDraft.maxRpm, 0, number, sizeof(number));
    snprintf(line, sizeof(line), "Max RPM: %s", number);
    display.drawStr(0, 53, line);
    display.drawStr(0, 64, "Push SAVE  Hold cancel");
    return;
  }

  const uint8_t stepNumber = static_cast<uint8_t>(jobStep) + 1U;
  snprintf(line, sizeof(line), "NEW JOB  %u/7", stepNumber);
  display.drawStr(0, 10, line);
  display.drawHLine(0, 12, 128);

  const char *label = "";
  switch (jobStep) {
    case JobStep::TARGET:
      label = "Target turns";
      snprintf(number, sizeof(number), "%lu", static_cast<unsigned long>(jobDraft.targetTurns));
      break;
    case JobStep::COIL_WIDTH:
      label = "Coil width mm";
      drawFloat(jobDraft.coilWidthMm, 1, number, sizeof(number));
      break;
    case JobStep::PITCH:
      label = "Wire pitch mm/rev";
      drawFloat(jobDraft.pitchMm, 3, number, sizeof(number));
      break;
    case JobStep::PITCH_TRIM:
      label = "Pitch trim percent";
      drawFloat(jobDraft.pitchTrimPercent, 1, number, sizeof(number));
      break;
    case JobStep::EDGE_DWELL:
      label = "Edge dwell turns";
      drawFloat(jobDraft.edgeDwellTurns, 1, number, sizeof(number));
      break;
    case JobStep::MAX_RPM:
      label = "Maximum RPM";
      drawFloat(jobDraft.maxRpm, 0, number, sizeof(number));
      break;
    case JobStep::RAMP:
      label = "Ramp RPM/sec";
      drawFloat(jobDraft.rampRpmPerSecond, 0, number, sizeof(number));
      break;
    case JobStep::SUMMARY:
      break;
  }
  display.drawStr(0, 27, label);
  display.setFont(u8g2_font_9x15B_tf);
  display.drawStr(4, 47, number);
  display.setFont(u8g2_font_6x12_tf);
  if (jobStep == JobStep::TARGET) {
    snprintf(line, sizeof(line), "Adjust x%lu  Push >",
             static_cast<unsigned long>(targetEditPlace));
    display.drawStr(0, 64, line);
  } else {
    display.drawStr(0, 64, "Push next  Hold cancel");
  }
}

void drawBootFrame(uint8_t frame) {
  display.clearBuffer();

  // Twinkling stars above a scrolling wireframe horizon.
  static const uint8_t stars[][2] = {
      {5, 7}, {17, 20}, {29, 5}, {43, 17}, {58, 8}, {70, 21}, {84, 6}, {119, 16}};
  for (uint8_t i = 0; i < sizeof(stars) / sizeof(stars[0]); ++i) {
    if (((frame + i) & 0x03U) != 0) display.drawPixel(stars[i][0], stars[i][1]);
  }

  // A striped synthwave sun.
  display.drawDisc(104, 24, 13);
  display.setDrawColor(0);
  display.drawHLine(91, 23, 27);
  display.drawHLine(92, 27, 25);
  display.drawHLine(94, 31, 21);
  display.setDrawColor(1);

  const uint8_t horizon = 39;
  display.drawHLine(0, horizon, 128);
  for (int16_t bottomX = -32; bottomX <= 160; bottomX += 16) {
    display.drawLine(64, horizon, bottomX, 63);
  }
  for (uint8_t row = 0; row < 5; ++row) {
    const uint8_t phase = static_cast<uint8_t>((frame * 2U + row * row * 3U) % 24U);
    const uint8_t y = static_cast<uint8_t>(40U + phase);
    if (y < 64) display.drawHLine(0, y, 128);
  }

  if (frame >= 2) {
    display.setFont(u8g2_font_9x15B_tf);
    display.drawStr(3, 17, "COIL");
  }
  if (frame >= 5) {
    display.setFont(u8g2_font_6x12_tf);
    display.drawStr(7, 30, "W I N D E R");
  }
  if (frame >= 10 && (frame & 1U)) display.drawFrame(0, 0, 128, 64);

  display.sendBuffer();
}

void playBootAnimation() {
  for (uint8_t frame = 0; frame < 14; ++frame) {
    drawBootFrame(frame);
    delay(45);
  }
  display.clearDisplay();
}

void updateDisplay() {
  const uint32_t now = millis();
  if (screen == Screen::MESSAGE && static_cast<int32_t>(now - messageUntil) >= 0) {
    screen = Screen::MENU;
  }
  if (now - lastDisplayUpdate < DISPLAY_PERIOD_MS) return;
  lastDisplayUpdate = now;

  display.clearBuffer();
  switch (screen) {
    case Screen::ACTIVE: drawActive(); break;
    case Screen::MENU: drawMenu(); break;
    case Screen::EDIT: drawEdit(); break;
    case Screen::JOG: drawJog(); break;
    case Screen::BABY_STEP: drawBabyStep(); break;
    case Screen::GEOMETRY: drawGeometry(); break;
    case Screen::WIZARD: drawWizard(); break;
    case Screen::NEW_JOB: drawNewJob(); break;
    case Screen::MESSAGE: drawMessage(); break;
  }
  display.sendBuffer();
}

}  // namespace

void setup() {
  pinMode(Hardware::BEEPER, OUTPUT);
  digitalWrite(Hardware::BEEPER, LOW);
  Serial.begin(115200);

  const bool loaded = loadSettings(settings);
  if (!loaded) saveSettings(settings);
  motionBegin();
  applySettingsToMotion();
  motionBypassTarget();
  motionSetXReferenced(false);  // There is no homing switch; position is unknown after reset.

  // ST7920 modules use the physical contrast trimmer; setContrast() is not a
  // valid control for this panel. A conservative serial clock is friendlier to
  // clone displays and long ribbon cables.
  display.setBusClock(100000UL);
  display.begin();
  display.clearDisplay();
  playBootAnimation();
  if (!settings.setupComplete) {
    wizardStep = WizardStep::INTRO;
    screen = Screen::WIZARD;
  }
  lastMotionUpdate = millis();
  lastDisplayUpdate = 0;

  Serial.println(F("Coil winder ready"));
  if (!loaded) Serial.println(F("EEPROM invalid; using factory defaults"));
  beep(30);
}

void loop() {
  updateButton();
  handleEncoder(motionTakeEncoderDelta());
  updateMotion();
  updateDisplay();
}
