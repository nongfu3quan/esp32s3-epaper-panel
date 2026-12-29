// Exercise the actual lookup code on every date. assets.mjs compares the result
// with the SHA-256 of the three uncompressed tables in 0ce5536.
#include <cassert>
#include "lunar.h"

int main()
{
  LunarDay day{};
  char text[16]{};
  assert(!lunarAt(2023, 12, 31, day) && !lunarAt(2036, 1, 1, day));
  for (int n = 0; n < 4383; ++n) {
    int y, m, d;
    civilFromDays(daysFromCivil(2024, 1, 1) + n, y, m, d);
    assert(lunarAt(y, m, d, day));
    assert(day.fest <= FEST_COUNT && day.term < 25 && day.lm >= 1 && day.lm <= 12);
    lunarDayCn(day.ld, text, sizeof(text));
    assert(*text && day.ld > 0 && day.ld <= 30);
    printf("%d,%d,%d\n", (day.lm << 7) | (day.ld << 1) | day.leap, day.term, day.fest);
  }
}
