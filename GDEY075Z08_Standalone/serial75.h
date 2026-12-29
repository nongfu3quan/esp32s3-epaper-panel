#pragma once
#include <stdint.h>
#include <string.h>

// Ordinary shortcuts also work without a line ending. Reset always takes two
// terminated lines. Ignore entire invalid/oversize lines, including their tails.
struct SerialCommands {
  char line[32]{};
  unsigned used = 0;
  bool invalid = false, armed = false;
  uint32_t lastByte = 0, armedAt = 0;

  template<class Emit>
  void finish(uint32_t now, bool terminated, Emit emit) {
    if (!used && !invalid) return;  // CRLF
    const bool confirm = armed && uint32_t(now - armedAt) < 30000U;
    armed = false;
    line[used] = 0;
    if (!invalid) {
      if (!strcmp(line, "RESET")) {
        if (terminated) { armed = true; armedAt = now; emit('?',0,0,0); }
      } else if (terminated && !strcmp(line, "WIFI SETUP")) {
        emit('W',0,0,0);
      } else if (terminated && !strcmp(line, "WIFI STOP")) {
        emit('X',0,0,0);
      } else if (!strcmp(line, "CONFIRM RESET")) {
        if (terminated && confirm) emit('!',0,0,0);
      } else {
        const char c = line[0];
        if (used == 1 && strchr("nNbBmMkKqQlG", c)) emit(c,0,0,0);
        else if (strchr("pLGVT", c)) {
          unsigned values[3]{};
          const char* p = line + 1;
          for (int i = 0; i < (c == 'L' ? 3 : 1); ++i) {
            if (i && *p++ != ',') { invalid = true; break; }
            if (*p < '0' || *p > '9') { invalid = true; break; }
            while (*p >= '0' && *p <= '9') {
              values[i] = 10 * values[i] + (*p++ - '0');
              if (values[i] > 65535) { invalid = true; break; }
            }
            if (invalid) break;
          }
          if (!invalid && !*p) emit(c,values[0],values[1],values[2]);
        }
      }
    }
    used = 0;
    invalid = false;
  }

  template<class Emit>
  void feed(int byte, uint32_t now, Emit emit) {
    if (byte == '\r' || byte == '\n') { finish(now,true,emit); return; }
    lastByte = now;
    if (byte < 32 || byte > 126 || used >= sizeof(line)-1) invalid = true;
    else if (!invalid) line[used++] = char(byte);
  }

  template<class Emit>
  void idle(uint32_t now, Emit emit) {
    if (armed && uint32_t(now - armedAt) >= 30000U) armed = false;
    // Only self-contained shortcuts are eligible for the old no-Enter mode.
    if (used && !invalid && strchr("nNpBbMmKkQqLlGVT",line[0]) &&
        uint32_t(now - lastByte) >= 250U) finish(now,false,emit);
  }
};
