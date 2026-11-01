#pragma once
// Weather from kismet (GET /v1/weather). kismet fetches Open-Meteo and caches
// it; the clock only shows what kismet hands it. Nothing is saved to flash:
// after a reboot the weather appears with the first fetch.
//
// Shown on the Day and Good morning screens: a pixel icon and the current
// temperature. Hidden when kismet's data is over 3 hours old (kismet keeps
// answering with its last copy, marked stale, while Open-Meteo is down).

#include <stdint.h>
#include <time.h>

// The icon to draw, from kismet's "condition" names.
enum class Sky : uint8_t { Sun, PartlyCloudy, Cloud, Fog, Rain, Snow, Storm };

struct Weather {
  bool valid;  // false: nothing to show
  int tempF;
  Sky sky;
  bool day;    // sun up at kismet's location: false shows a moon for clear skies
};

namespace weather {

// Call from loop() once the time is valid. Fetches every 10 minutes (a minute
// after a failure). Blocks for up to a few seconds when kismet is slow.
void poll();

// What to show at UTC time t.
Weather at(time_t t);

}  // namespace weather
