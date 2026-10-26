#include "jokes.h"

#include <Arduino.h>
#include <LittleFS.h>

#include "audio.h"

namespace jokes {

constexpr int MAX_JOKES = 40;
static String paths[MAX_JOKES];
static int n = 0;
static int last = -1;

void begin() {
  n = 0;
  File dir = LittleFS.open("/jokes");
  if (!dir || !dir.isDirectory()) {
    Serial.println("Jokes: no /jokes folder");
    return;
  }
  for (File f = dir.openNextFile(); f && n < MAX_JOKES; f = dir.openNextFile()) {
    String name = f.name();  // just the file name, e.g. "tts-1.wav"
    if (!f.isDirectory() && name.endsWith(".wav")) paths[n++] = "/jokes/" + name;
  }
  Serial.printf("Jokes: %d found\n", n);
}

bool play(float volume) {
  if (n == 0) return false;
  int pick = random(n);
  if (n > 1 && pick == last) pick = (pick + 1 + random(n - 1)) % n;  // never twice in a row
  last = pick;
  return audio::start(paths[pick].c_str(), volume);
}

int count() { return n; }

}  // namespace jokes
