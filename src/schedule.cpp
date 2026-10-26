#include "schedule.h"

// clang-format off
Schedule schedule = {
  //               wind-down  bedtime   stay in bed  OK to get up  day mode
  /* school  */ { 20*60+40, 21*60,     5*60+45,     6*60+45,      7*60+30 },
  /* weekend */ { 20*60+40, 21*60,     5*60+45,     6*60,         8*60    },
  /* summer  */ { 21*60+40, 22*60,     -1,          -1,           6*60    },
  /* summerMode */ false,
  /* oneNight   */ {false, 0, 0, 0, {}},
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

// Days since 1970-01-01 for a calendar date (Howard Hinnant's days_from_civil).
// Lets "the morning after" be date + 1 across month and year ends.
static long dayNumber(int y, int m, int d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

static long dayNumber(const tm& t) { return dayNumber(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday); }

static long oneNightDay(const Schedule& s) {
  return dayNumber(s.oneNight.year, s.oneNight.month, s.oneNight.day);
}

// tm_wday: 0 = Sunday ... 6 = Saturday.
// Tonight is a school night if tomorrow is a school day: Sunday to Thursday.
static const DayPlan& eveningPlan(const tm& t, const Schedule& s) {
  if (s.oneNight.active && dayNumber(t) == oneNightDay(s)) return s.oneNight.plan;
  if (s.summerMode) return s.summer;
  return (t.tm_wday >= 0 && t.tm_wday <= 4) ? s.school : s.weekend;
}

// This morning is a school morning Monday to Friday.
static const DayPlan& morningPlan(const tm& t, const Schedule& s) {
  if (s.oneNight.active && dayNumber(t) == oneNightDay(s) + 1) return s.oneNight.plan;
  if (s.summerMode) return s.summer;
  return (t.tm_wday >= 1 && t.tm_wday <= 5) ? s.school : s.weekend;
}

ModeInfo modeAt(const tm& t, const Schedule& s) {
  const int m = t.tm_hour * 60 + t.tm_min;
  const DayPlan& evening = eveningPlan(t, s);
  const DayPlan& morning = morningPlan(t, s);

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
