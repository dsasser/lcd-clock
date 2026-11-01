#pragma once
// Countdowns and special days for the Day screen: "Level 10 in 5 days!",
// "12 days to Christmas", "Happy Halloween!". The face shows the line in place
// of the weekday, taking turns with it every few seconds (all day on the day
// itself).

#include <stddef.h>
#include <time.h>

namespace special {

// The line for this local date, or "" when nothing is close. Ages come from
// BIRTH_YEAR, so it stays right every year. Returns true on the day itself
// (shown all day, not taking turns with the weekday).
bool lineFor(const tm& local, char* out, size_t n);

}  // namespace special
