#include "special.h"

#include <Arduino.h>

#include "config.h"

namespace special {

namespace {

// Whole days from `today` to month/day (this year, or next if it's passed).
// Noon on both sides keeps daylight-saving changes out of the count.
int daysUntil(const tm& today, int month, int day, int* year = nullptr) {
  tm a = today;
  a.tm_hour = 12, a.tm_min = 0, a.tm_sec = 0, a.tm_isdst = -1;
  tm b = a;
  b.tm_mon = month - 1, b.tm_mday = day;
  time_t ta = mktime(&a), tb = mktime(&b);
  if (tb < ta - 3600) {  // already passed this year
    b.tm_year += 1;
    b.tm_isdst = -1;
    tb = mktime(&b);
  }
  if (year) *year = b.tm_year + 1900;
  return (int)((tb - ta + 43200) / 86400);
}

// Thanksgiving: the fourth Thursday of November, in `year`.
int thanksgivingDay(int year) {
  tm nov1 = {};
  nov1.tm_year = year - 1900, nov1.tm_mon = 10, nov1.tm_mday = 1, nov1.tm_hour = 12, nov1.tm_isdst = -1;
  mktime(&nov1);  // fills in tm_wday
  return 1 + (4 - nov1.tm_wday + 7) % 7 + 21;
}

struct Event {
  const char* name;  // "Christmas"
  const char* today; // "Merry Christmas!"
  int month, day;
  int window;        // start counting down this many days before
};

}  // namespace

bool lineFor(const tm& local, char* out, size_t n) {
  out[0] = '\0';
  const int year = local.tm_year + 1900;

  // His birthday first: it's the one he'll count down to. In the clock's own
  // words, a birthday is the next level.
  int byear;
  const int toBirthday = daysUntil(local, BIRTH_MONTH, BIRTH_DAY, &byear);
  const int level = byear - BIRTH_YEAR;
  if (toBirthday == 0) {
    snprintf(out, n, "LEVEL %d TODAY!", level);
    return true;
  }

  const Event events[] = {
      {"Christmas", "Merry Christmas!", 12, 25, 24},
      {"Halloween", "Happy Halloween!", 10, 31, 7},
      {"Thanksgiving", "Happy Thanksgiving!", 11, thanksgivingDay(year), 3},
      {"New Year", "Happy New Year!", 1, 1, 1},
  };
  int best = 1000;
  const Event* next = nullptr;
  for (const Event& e : events) {
    const int d = daysUntil(local, e.month, e.day);
    if (d == 0) {
      snprintf(out, n, "%s", e.today);
      return true;
    }
    if (d <= e.window && d < best) best = d, next = &e;
  }
  if (local.tm_mon == 11 && local.tm_mday == 31) {
    snprintf(out, n, "New Year's Eve!");
    return true;
  }

  // The birthday wins over a holiday when it's at least as close.
  if (toBirthday <= 30 && toBirthday <= best) {
    if (toBirthday == 1) snprintf(out, n, "Level %d tomorrow!", level);
    else snprintf(out, n, "Level %d in %d days!", level, toBirthday);
  } else if (next) {
    if (best == 1) snprintf(out, n, "%s is tomorrow!", next->name);
    else snprintf(out, n, "%d days to %s", best, next->name);
  }  return false;
}

}  // namespace special
