#pragma once

#include <Arduino.h>

struct MotionSnapshot {
  int32_t spindleSteps;
  int32_t xPositionSteps;
  int8_t spindleDirection;
  int8_t traverseDirection;
  bool targetHit;
  bool targetArmed;
  bool xReferenced;
};

void motionBegin();
void motionSetCalibration(float yStepsPerRev, bool reverseX, bool reverseY);
void motionSetEdgeDwell(float turns, float yStepsPerRev);
void motionSetXBounds(int32_t minSteps, int32_t maxSteps);
void motionSetXReferenced(bool referenced);
void motionZeroX();
void motionSetSynchronizedRates(float spindleStepsPerSecond,
                                float traverseStepsPerSecond);
void motionImmediateStop();

void motionJogX(int32_t relativeSteps, uint32_t stepRate);
void motionBabyStepX(int32_t relativeSteps, uint32_t stepRate);
void motionCancelJog();
void motionJogY(int32_t relativeSteps, uint32_t stepRate);
void motionCancelYJog();

void motionResetWindCount();
void motionSetTargetTurns(uint32_t turns, float yStepsPerRev);
void motionBypassTarget();
bool motionConsumeTargetHit();

int16_t motionTakeEncoderDelta();
bool motionConsumeRawStop();
MotionSnapshot motionSnapshot();
