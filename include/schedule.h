#pragma once
// The sleep/wake schedule: which mode the clock is in at a given local time.
//
// Modes, in the order a school night runs through them:
//   WindDown   "Get ready for bed" (Alexa's 8:40 announcement)
//   Bedtime    moon, dim. Also covers the early morning until StayInBed
//   StayInBed  sleepy sun; the XP bar fills toward the wake time
//   OkToGetUp  full sun, "LEVEL UP!"
//   Day        normal screen
//
// Times are minutes after midnight (8:40 PM = 20*60+40 = 1240), or -1 for
// "this phase isn't used" (summer has no wake signal).

#include <stdint.h>
#include <time.h>

enum class Mode : uint8_t { Day, WindDown, Bedtime, StayInBed, OkToGetUp };

const char* modeName(Mode m);

struct DayPlan {
  int16_t windDown;   // evening: "Get ready for bed"
  int16_t bedtime;    // evening: moon
  int16_t stayInBed;  // morning: XP bar starts (-1 = no wake signal)
  int16_t okToGetUp;  // morning: XP bar full
  int16_t dayMode;    // morning: back to the normal screen
};

// "Tonight only": different times for one evening and the morning after.
struct OneNight {
  bool active;
  int16_t year;  // the evening's date
  int8_t month, day;
  DayPlan plan;
};

struct Schedule {
  DayPlan school;   // school nights (Sun-Thu) and school mornings (Mon-Fri)
  DayPlan weekend;  // Fri/Sat nights, Sat/Sun mornings
  DayPlan summer;   // used every day while summerMode is on
  bool summerMode;
  OneNight oneNight;
};

// The defaults, matching the Alexa routines (2026-10-25). Settings from kismet
// (settings.cpp) replace them when they arrive.
extern Schedule schedule;

struct ModeInfo {
  Mode mode;
  float progress;  // StayInBed only: 0.0 at its start, 1.0 at the wake time
  int16_t wakeAt;  // StayInBed/OkToGetUp: the wake time, minutes after midnight
};

ModeInfo modeAt(const tm& local, const Schedule& s);
