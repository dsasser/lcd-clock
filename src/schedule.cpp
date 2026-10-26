#include "schedule.h"

// clang-format off
Schedule schedule = {
  //               wind-down  bedtime   stay in bed  OK to get up  day mode
  /* school  */ { 20*60+40, 21*60,     5*60+45,     6*60+45,      7*60+30 },
  /* weekend */ { 20*60+40, 21*60,     5*60+45,     6*60,         8*60    },
  /* summer  */ { 21*60+40, 22*60,     -1,          -1,           6*60    },
  /* summerMode */ false,
};
// clang-format on

const char* modeName(Mode m) {
  switch (m) {
    case Mode::Day: return "day";
    case Mode::WindDown: return "wind-down";
    case Mode::Bedtime: return "bedtime";
    case Mode::StayInBed: return "stay in bed";
    case Mode::OkToGetUp: return "OK to get up";
  }
  return "?";
}

// tm_wday: 0 = Sunday ... 6 = Saturday.
// Tonight is a school night if tomorrow is a school day: Sunday to Thursday.
static const DayPlan& eveningPlan(int wday, const Schedule& s) {
  if (s.summerMode) return s.summer;
  return (wday >= 0 && wday <= 4) ? s.school : s.weekend;
}

// This morning is a school morning Monday to Friday.
static const DayPlan& morningPlan(int wday, const Schedule& s) {
  if (s.summerMode) return s.summer;
  return (wday >= 1 && wday <= 5) ? s.school : s.weekend;
}

ModeInfo modeAt(const tm& t, const Schedule& s) {
  const int m = t.tm_hour * 60 + t.tm_min;
  const DayPlan& evening = eveningPlan(t.tm_wday, s);
  const DayPlan& morning = morningPlan(t.tm_wday, s);

  // Evening: from wind-down until midnight.
  if (evening.windDown >= 0 && m >= evening.windDown) {
    return {m >= evening.bedtime ? Mode::Bedtime : Mode::WindDown, 0, -1};
  }

  // After midnight, the night carries on until this morning's first phase.
  if (morning.stayInBed < 0) {  // no wake signal (summer)
    return {m < morning.dayMode ? Mode::Bedtime : Mode::Day, 0, -1};
  }
  if (m < morning.stayInBed) return {Mode::Bedtime, 0, -1};
  if (m < morning.okToGetUp) {
    // Count seconds too, so the bar moves smoothly instead of in minute steps.
    float done = (m - morning.stayInBed) * 60 + t.tm_sec;
    float span = (morning.okToGetUp - morning.stayInBed) * 60;
    return {Mode::StayInBed, done / span, morning.okToGetUp};
  }
  if (m < morning.dayMode) return {Mode::OkToGetUp, 1, morning.okToGetUp};
  return {Mode::Day, 0, -1};
}
