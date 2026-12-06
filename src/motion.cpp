#include "motion.h"

#include <Arduino.h>
#include <avr/interrupt.h>
#include <util/atomic.h>

#include "hardware.h"

namespace {

enum class XMode : uint8_t { STOPPED, SYNCHRONIZED, JOG };

volatile uint32_t yPhase = 0;
volatile uint32_t yPhaseIncrement = 0;
volatile uint32_t xPhase = 0;
volatile uint32_t xPhaseIncrement = 0;

volatile int32_t spindlePosition = 0;
volatile int32_t xPosition = 0;
volatile int32_t xMin = 0;
volatile int32_t xMax = 0;
volatile int32_t xJogTarget = 0;
volatile int32_t yJogTarget = 0;
volatile int32_t targetSpindleSteps = 0;
volatile int32_t edgeDwellSteps = 0;
volatile int32_t edgeDwellRemaining = 0;

volatile int8_t yDirection = 1;
volatile int8_t xLogicalDirection = 1;
volatile int8_t layerDirection = 1;
volatile bool xDirectionReversed = false;
volatile bool yDirectionReversed = false;
volatile bool targetArmed = false;
volatile bool targetWasHit = false;
volatile bool xIsReferenced = false;
volatile bool rawStopSeen = false;
volatile bool yJogActive = false;
volatile XMode xMode = XMode::STOPPED;

volatile int16_t encoderDelta = 0;
uint8_t encoderPrevious = 0;
int8_t encoderQuarterSteps = 0;

uint32_t phaseIncrementForRate(uint32_t stepsPerSecond) {
  if (stepsPerSecond > static_cast<uint32_t>(Hardware::MAX_STEP_RATE)) {
    stepsPerSecond = Hardware::MAX_STEP_RATE;
  }
  return static_cast<uint32_t>((static_cast<uint64_t>(stepsPerSecond) << 32) /
                               Hardware::MOTION_TICK_HZ);
}

uint32_t phaseIncrementForRate(float stepsPerSecond) {
  if (stepsPerSecond <= 0.0f) return 0;
  if (stepsPerSecond > Hardware::MAX_STEP_RATE) stepsPerSecond = Hardware::MAX_STEP_RATE;
  // Float math happens outside the ISR. The phase accumulator then preserves
  // sub-step/second rates without adding any floating-point work to the timer.
  const float increment = stepsPerSecond * (4294967296.0f / Hardware::MOTION_TICK_HZ);
  return static_cast<uint32_t>(increment + 0.5f);
}

inline void setYDirectionPin(int8_t logicalDirection) {
  const bool high = (logicalDirection > 0) ^ yDirectionReversed;
  if (high) {
    PORTF |= _BV(PF7);  // Mega D61 / RAMPS Y_DIR
  } else {
    PORTF &= ~_BV(PF7);
  }
}

inline void setXDirectionPin(int8_t logicalDirection) {
  const bool high = (logicalDirection > 0) ^ xDirectionReversed;
  if (high) {
    PORTF |= _BV(PF1);  // Mega D55 / RAMPS X_DIR
  } else {
    PORTF &= ~_BV(PF1);
  }
}

inline int32_t absolute32(int32_t value) {
  return value < 0 ? -value : value;
}

void stopFromInterrupt() {
  yPhaseIncrement = 0;
  xPhaseIncrement = 0;
  xMode = XMode::STOPPED;
  yJogActive = false;
}

void sampleEncoderFromInterrupt() {
  // Mega D31 is PC6 and D33 is PC4. INPUT_PULLUP makes idle state 0b11.
  const uint8_t pins = PINC;
  const uint8_t current = static_cast<uint8_t>(((pins >> PC6) & 1U) << 1U) |
                          static_cast<uint8_t>((pins >> PC4) & 1U);
  const uint8_t transition = static_cast<uint8_t>((encoderPrevious << 2U) | current);
  static const int8_t QUADRATURE_TABLE[16] = {
      0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  encoderQuarterSteps += QUADRATURE_TABLE[transition];
  encoderPrevious = current;
  if (encoderQuarterSteps >= 4) {
    if (encoderDelta < 32767) ++encoderDelta;
    encoderQuarterSteps = 0;
  } else if (encoderQuarterSteps <= -4) {
    if (encoderDelta > -32768) --encoderDelta;
    encoderQuarterSteps = 0;
  }
}

}  // namespace

ISR(TIMER1_COMPA_vect) {
  sampleEncoderFromInterrupt();

  // The knob button is D35 / PC2. Kill step generation on the raw edge; the UI
  // performs normal debouncing later. This keeps a manual stop independent of
  // LCD redraw time.
  if (!(PINC & _BV(PC2))) {
    if (yPhaseIncrement || xPhaseIncrement) {
      stopFromInterrupt();
      rawStopSeen = true;
    }
  }

  bool pulseY = false;
  bool pulseX = false;

  if (yPhaseIncrement) {
    const uint32_t previous = yPhase;
    yPhase += yPhaseIncrement;
    if (yPhase < previous) {
      pulseY = true;
      spindlePosition += yDirection;
      if (edgeDwellRemaining > 0) --edgeDwellRemaining;
      if (yJogActive && spindlePosition == yJogTarget) {
        yPhaseIncrement = 0;
        yJogActive = false;
      }
      if (targetArmed && targetSpindleSteps > 0 &&
          absolute32(spindlePosition) >= targetSpindleSteps) {
        stopFromInterrupt();
        targetArmed = false;
        targetWasHit = true;
      }
    }
  }

  if (xPhaseIncrement && edgeDwellRemaining == 0) {
    const uint32_t previous = xPhase;
    xPhase += xPhaseIncrement;
    if (xPhase < previous) {
      if (xMode == XMode::JOG) {
        if (xPosition == xJogTarget) {
          xPhaseIncrement = 0;
          xMode = XMode::STOPPED;
        } else {
          xLogicalDirection = xJogTarget > xPosition ? 1 : -1;
          setXDirectionPin(xLogicalDirection);
          xPosition += xLogicalDirection;
          pulseX = true;
          if (xPosition == xJogTarget) {
            xPhaseIncrement = 0;
            xMode = XMode::STOPPED;
          }
        }
      } else if (xMode == XMode::SYNCHRONIZED && xIsReferenced && xMax > xMin) {
        int8_t direction = static_cast<int8_t>(layerDirection * yDirection);
        int32_t next = xPosition + direction;
        if (next > xMax || next < xMin) {
          layerDirection = -layerDirection;
          direction = static_cast<int8_t>(layerDirection * yDirection);
          next = xPosition + direction;
        }
        if (next <= xMax && next >= xMin) {
          xLogicalDirection = direction;
          setXDirectionPin(direction);
          xPosition = next;
          pulseX = true;
          if ((xPosition == xMax && direction > 0) ||
              (xPosition == xMin && direction < 0)) {
            layerDirection = -layerDirection;
            edgeDwellRemaining = edgeDwellSteps;
          }
        }
      }
    }
  }

  // A few cycles after a possible direction change satisfies the A4988 setup
  // time before the rising step edge.
  asm volatile("nop\n\tnop\n\tnop\n\tnop\n\t");
  uint8_t pulseMask = 0;
  if (pulseX) pulseMask |= _BV(PF0);  // Mega D54 / X_STEP
  if (pulseY) pulseMask |= _BV(PF6);  // Mega D60 / Y_STEP
  if (pulseMask) {
    PORTF |= pulseMask;
    // A4988 requires a minimum 1 us high pulse. 20 nops = 1.25 us at 16 MHz.
    asm volatile(
        "nop\n\tnop\n\tnop\n\tnop\n\t"
        "nop\n\tnop\n\tnop\n\tnop\n\t"
        "nop\n\tnop\n\tnop\n\tnop\n\t"
        "nop\n\tnop\n\tnop\n\tnop\n\t"
        "nop\n\tnop\n\tnop\n\tnop\n\t");
    PORTF &= static_cast<uint8_t>(~pulseMask);
  }
}

void motionBegin() {
  pinMode(Hardware::X_STEP, OUTPUT);
  pinMode(Hardware::X_DIR, OUTPUT);
  pinMode(Hardware::X_ENABLE, OUTPUT);
  pinMode(Hardware::Y_STEP, OUTPUT);
  pinMode(Hardware::Y_DIR, OUTPUT);
  pinMode(Hardware::Y_ENABLE, OUTPUT);
  pinMode(Hardware::ENCODER_A, INPUT_PULLUP);
  pinMode(Hardware::ENCODER_B, INPUT_PULLUP);
  pinMode(Hardware::ENCODER_BUTTON, INPUT_PULLUP);

  digitalWrite(Hardware::X_STEP, LOW);
  digitalWrite(Hardware::Y_STEP, LOW);
  digitalWrite(Hardware::X_ENABLE, LOW);
  digitalWrite(Hardware::Y_ENABLE, LOW);

  const uint8_t pins = PINC;
  encoderPrevious = static_cast<uint8_t>(((pins >> PC6) & 1U) << 1U) |
                    static_cast<uint8_t>((pins >> PC4) & 1U);

  noInterrupts();
  TCCR1A = 0;
  TCCR1B = 0;
  TCNT1 = 0;
  OCR1A = static_cast<uint16_t>((F_CPU / 8UL / Hardware::MOTION_TICK_HZ) - 1UL);
  TCCR1B |= _BV(WGM12);  // CTC
  TCCR1B |= _BV(CS11);   // prescaler 8
  TIMSK1 |= _BV(OCIE1A);
  interrupts();
}

void motionSetCalibration(float, bool reverseX, bool reverseY) {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    xDirectionReversed = reverseX;
    yDirectionReversed = reverseY;
    setXDirectionPin(xLogicalDirection);
    setYDirectionPin(yDirection);
  }
}

void motionSetEdgeDwell(float turns, float yStepsPerRev) {
  double calculated = static_cast<double>(turns) * yStepsPerRev;
  if (calculated < 0.0) calculated = 0.0;
  if (calculated > 2147483647.0) calculated = 2147483647.0;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    edgeDwellSteps = static_cast<int32_t>(calculated + 0.5);
    if (edgeDwellRemaining > edgeDwellSteps) edgeDwellRemaining = edgeDwellSteps;
  }
}

void motionSetXBounds(int32_t minSteps, int32_t maxSteps) {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    xMin = minSteps;
    xMax = maxSteps;
  }
}

void motionSetXReferenced(bool referenced) {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { xIsReferenced = referenced; }
}

void motionZeroX() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    xPosition = 0;
    layerDirection = 1;
    edgeDwellRemaining = 0;
    xIsReferenced = true;
  }
}

void motionSetSynchronizedRates(float spindleStepsPerSecond,
                                float traverseStepsPerSecond) {
  if (spindleStepsPerSecond > Hardware::MAX_STEP_RATE) spindleStepsPerSecond = Hardware::MAX_STEP_RATE;
  if (spindleStepsPerSecond < -Hardware::MAX_STEP_RATE) spindleStepsPerSecond = -Hardware::MAX_STEP_RATE;
  if (traverseStepsPerSecond < 0) traverseStepsPerSecond = -traverseStepsPerSecond;

  const int8_t newYDirection = spindleStepsPerSecond < 0 ? -1 : 1;
  const uint32_t yIncrement = phaseIncrementForRate(
      spindleStepsPerSecond < 0 ? -spindleStepsPerSecond : spindleStepsPerSecond);
  const uint32_t xIncrement = phaseIncrementForRate(traverseStepsPerSecond);

  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    yJogActive = false;
    yDirection = newYDirection;
    setYDirectionPin(yDirection);
    xLogicalDirection = static_cast<int8_t>(layerDirection * yDirection);
    setXDirectionPin(xLogicalDirection);
    xMode = xIncrement ? XMode::SYNCHRONIZED : XMode::STOPPED;
    yPhaseIncrement = yIncrement;
    xPhaseIncrement = xIncrement;
  }
}

void motionImmediateStop() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { stopFromInterrupt(); }
}

void motionJogX(int32_t relativeSteps, uint32_t stepRate) {
  if (!relativeSteps) return;
  const uint32_t increment = phaseIncrementForRate(stepRate);
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    xJogTarget += relativeSteps;
    // If this is the first jog after synchronized motion, begin from reality.
    if (xMode != XMode::JOG) xJogTarget = xPosition + relativeSteps;
    xLogicalDirection = xJogTarget > xPosition ? 1 : -1;
    setXDirectionPin(xLogicalDirection);
    yPhaseIncrement = 0;
    xMode = XMode::JOG;
    xPhaseIncrement = increment;
  }
}

void motionBabyStepX(int32_t relativeSteps, uint32_t stepRate) {
  if (!relativeSteps) return;
  const uint32_t increment = phaseIncrementForRate(stepRate);
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    // Move the guide and both software endpoints together. This makes the
    // correction a true traverse offset instead of changing the job width.
    xMin += relativeSteps;
    xMax += relativeSteps;
    xJogTarget += relativeSteps;
    if (xMode != XMode::JOG) xJogTarget = xPosition + relativeSteps;
    xLogicalDirection = xJogTarget > xPosition ? 1 : -1;
    setXDirectionPin(xLogicalDirection);
    yPhaseIncrement = 0;
    xMode = XMode::JOG;
    xPhaseIncrement = increment;
  }
}

void motionCancelJog() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    xPhaseIncrement = 0;
    xJogTarget = xPosition;
    xMode = XMode::STOPPED;
  }
}

void motionJogY(int32_t relativeSteps, uint32_t stepRate) {
  if (!relativeSteps) return;
  const uint32_t increment = phaseIncrementForRate(stepRate);
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    if (yJogActive) {
      yJogTarget += relativeSteps;
    } else {
      yJogTarget = spindlePosition + relativeSteps;
    }
    if (yJogTarget == spindlePosition) {
      yPhaseIncrement = 0;
      yJogActive = false;
    } else {
      yDirection = yJogTarget > spindlePosition ? 1 : -1;
      setYDirectionPin(yDirection);
      xPhaseIncrement = 0;
      xMode = XMode::STOPPED;
      yJogActive = true;
      yPhaseIncrement = increment;
    }
  }
}

void motionCancelYJog() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    yPhaseIncrement = 0;
    yJogTarget = spindlePosition;
    yJogActive = false;
  }
}

void motionResetWindCount() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    spindlePosition = 0;
    targetWasHit = false;
    targetArmed = targetSpindleSteps > 0;
  }
}

void motionSetTargetTurns(uint32_t turns, float yStepsPerRev) {
  uint64_t steps = static_cast<uint64_t>(turns * yStepsPerRev + 0.5f);
  if (steps > 2147483647ULL) steps = 2147483647ULL;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    targetSpindleSteps = static_cast<int32_t>(steps);
    targetWasHit = false;
    targetArmed = targetSpindleSteps > 0 && absolute32(spindlePosition) < targetSpindleSteps;
  }
}

void motionBypassTarget() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    targetArmed = false;
    targetWasHit = false;
  }
}

bool motionConsumeTargetHit() {
  bool hit;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    hit = targetWasHit;
    targetWasHit = false;
  }
  return hit;
}

int16_t motionTakeEncoderDelta() {
  int16_t delta;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    delta = encoderDelta;
    encoderDelta = 0;
  }
  return delta;
}

bool motionConsumeRawStop() {
  bool stopped;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    stopped = rawStopSeen;
    rawStopSeen = false;
  }
  return stopped;
}

MotionSnapshot motionSnapshot() {
  MotionSnapshot snapshot{};
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    snapshot.spindleSteps = spindlePosition;
    snapshot.xPositionSteps = xPosition;
    snapshot.spindleDirection = yDirection;
    snapshot.traverseDirection = layerDirection;
    snapshot.targetHit = targetWasHit;
    snapshot.targetArmed = targetArmed;
    snapshot.xReferenced = xIsReferenced;
  }
  return snapshot;
}
