// Replays an Afterburner telnet/serial log (lines like "I (10:51:57.894) JSONout: {...}") through the state table
// and reports what would have been sent over LoRa, with airtime and duty cycle.
//   pio run -e replay                         (builds it; needs a host C++ compiler, see README)
//   .pio/build/replay/program AB.log          (program.exe on Windows)
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "ab_state.h"

static double airtimeMs(int bytes, int sf, double bwKHz = 125.0) {
  double tsym = (double)(1 << sf) / (bwKHz * 1000.0) * 1000.0;
  bool de = tsym > 16.0;
  double num = 8.0 * bytes - 4.0 * sf + 28 + 16;
  double den = 4.0 * (sf - (de ? 2 : 0));
  double npay = 8 + fmax(ceil(num / den) * 5, 0);
  return (8 + 4.25) * tsym + npay * tsym;
}

int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s AB.log\n", argv[0]); return 1; }
  FILE* f = fopen(argv[1], "r");
  if (!f) { perror("open"); return 1; }

  struct Line { uint32_t ms; std::string json; };
  std::vector<Line> lines;
  char buf[16384];
  while (fgets(buf, sizeof buf, f)) {
    int h, m, s, ms;
    if (sscanf(buf, "I (%d:%d:%d.%d) JSONout: ", &h, &m, &s, &ms) != 4) continue;
    char* j = strstr(buf, "JSONout: ");
    if (!j) continue;
    j += 9;
    size_t n = strlen(j);
    while (n && (j[n - 1] == '\n' || j[n - 1] == '\r')) n--;
    lines.push_back({(uint32_t)(((h * 60 + m) * 60 + s) * 1000 + ms), std::string(j, n)});
  }
  fclose(f);
  if (lines.empty()) { fprintf(stderr, "no JSONout lines found\n"); return 1; }

  ab::StateTable t;
  t.setLink(true);
  uint32_t t0 = lines[0].ms, clock = 0;
  int nEvent = 0, nSnap = 0, nCfg = 0, nBad = 0, nExt = 0;
  double bytesTotal = 0, at7 = 0, at9 = 0, at10 = 0;
  size_t jsonBytes = 0;

  auto account = [&](const char* kind, uint32_t now, int frameBytes) {
    double a7 = airtimeMs(frameBytes, 7), a9 = airtimeMs(frameBytes, 9), a10 = airtimeMs(frameBytes, 10);
    at7 += a7; at9 += a9; at10 += a10; bytesTotal += frameBytes;
    printf("%7.1fs  %-8s %2d B  (SF7 %4.0f ms, SF9 %4.0f ms)", now / 1000.0, kind, frameBytes, a7, a9);
  };
  auto pollNow = [&](uint32_t now) {
    for (;;) {
      ab::StateTable::Kind k = t.poll(now);
      if (k == ab::StateTable::None) break;
      if (k == ab::StateTable::Config) {
        ab::Config c; t.fillConfig(c);
        account("CONFIG", now, 4 + 11 + (int)strlen(c.sysVer) + 4);
        printf("  thermostat %u step %u ver %s\n", c.thermostat, c.thermStep, c.sysVer);
        nCfg++;
      } else {
        ab::Status s; t.fillStatus(s, k == ab::StateTable::Event);
        account(k == ab::StateTable::Event ? "EVENT" : "SNAPSHOT", now, 4 + (s.hasExt ? 11 : 7) + 4);
        printf("  run %u err %u cur %.1f des %.1f fuel %u frost %d low %d ab %d%s\n", s.runState, s.errorState, s.tempCurrent10 / 10.0,
               s.tempDesired10 / 10.0, s.fuelAlarm, s.frost, s.lowBatt, s.abUp, s.hasExt ? "  +ext" : "");
        if (k == ab::StateTable::Event) nEvent++; else nSnap++;
        if (s.hasExt) nExt++;
      }
    }
  };

  for (size_t i = 0; i < lines.size(); i++) {
    uint32_t target = lines[i].ms - t0;
    while (clock + 250 < target) { clock += 250; pollNow(clock); }
    clock = target;
    if (!t.onFrame(lines[i].json.c_str(), lines[i].json.size())) nBad++;
    jsonBytes += lines[i].json.size();
    pollNow(clock);
  }
  double dur = (lines.back().ms - t0) / 1000.0;
  printf("\n--- %zu JSON lines (%zu bytes) over %.1f s ---\n", lines.size(), jsonBytes, dur);
  printf("sent: %d config, %d events, %d snapshots (%d with ext); %d unparsable lines\n", nCfg, nEvent, nSnap, nExt, nBad);
  int pk = nCfg + nEvent + nSnap;
  printf("LoRa bytes: %.0f   (about %.0f%% of the Afterburner's JSON text)\n", bytesTotal, 100.0 * bytesTotal / (double)jsonBytes);
  printf("airtime over %.0f s: SF7 %.1f s (%.3f%%), SF9 %.1f s (%.3f%%), SF10 %.1f s (%.3f%%)  [%d packets]\n", dur,
         at7 / 1000, at7 / 10.0 / dur, at9 / 1000, at9 / 10.0 / dur, at10 / 1000, at10 / 10.0 / dur, pk);
  return 0;
}
