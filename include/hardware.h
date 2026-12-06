#pragma once

#include <Arduino.h>

namespace Hardware {

// RAMPS 1.4 stepper sockets (Arduino Mega pin numbers).
constexpr uint8_t X_STEP = 54;
constexpr uint8_t X_DIR = 55;
constexpr uint8_t X_ENABLE = 38;
constexpr uint8_t Y_STEP = 60;
constexpr uint8_t Y_DIR = 61;
constexpr uint8_t Y_ENABLE = 56;

// RepRapDiscount Full Graphic Smart Controller through the RAMPS adapter.
constexpr uint8_t LCD_CLOCK = 23;
constexpr uint8_t LCD_DATA = 17;
constexpr uint8_t LCD_CS = 16;
constexpr uint8_t ENCODER_A = 31;
constexpr uint8_t ENCODER_B = 33;
constexpr uint8_t ENCODER_BUTTON = 35;
constexpr uint8_t BEEPER = 37;

constexpr uint32_t MOTION_TICK_HZ = 20000UL;
constexpr int32_t MAX_STEP_RATE = 18000;

}  // namespace Hardware
