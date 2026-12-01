/* Minimal libuuid replacement: random v4 UUIDs for libgamestream. */
#include <stdio.h>

#include "uuid/uuid.h"

static void random_bytes(unsigned char* buf, int n) {
  FILE* f = fopen("/dev/urandom", "rb");
  if (f) {
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got == (size_t)n) return;
  }
  /* Fallback: not cryptographically strong, but only used as a request id. */
  unsigned long x = (unsigned long)&buf;
  for (int i = 0; i < n; i++) {
    x = x * 6364136223846793005UL + 1442695040888963407UL;
    buf[i] = (unsigned char)(x >> 33);
  }
}

void uuid_generate_random(uuid_t out) {
  random_bytes(out, 16);
  out[6] = (unsigned char)((out[6] & 0x0F) | 0x40);  /* version 4 */
  out[8] = (unsigned char)((out[8] & 0x3F) | 0x80);  /* variant 10 */
}

void uuid_unparse(const uuid_t uu, char* out) {
  snprintf(out, 37,
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           uu[0], uu[1], uu[2], uu[3], uu[4], uu[5], uu[6], uu[7], uu[8], uu[9],
           uu[10], uu[11], uu[12], uu[13], uu[14], uu[15]);
}
