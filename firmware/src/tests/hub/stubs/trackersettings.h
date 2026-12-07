// Test stub of TrackerSettings: only what btparahub.cpp uses
#pragma once
#include "zstub.h"
struct TrackerSettings {
  static constexpr int BT_CHANNELS = 8;
  static constexpr uint16_t MIN_PWM = 988;
  static constexpr uint16_t MAX_PWM = 2012;
  static constexpr uint16_t PPM_CENTER = 1500;
  void setDataBtRmt(const char *) {}
};
extern TrackerSettings trkset;
