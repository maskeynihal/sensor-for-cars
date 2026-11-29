// SIM-ONLY Wokwi custom chip: stand-in for a u-blox NEO-6M GPS module.
//
// Pins : VCC, GND (unused), TX (chip -> MCU RX), RX (MCU -> chip, ignored).
// UART : 9600 8N1. Once per sim second emits $GPRMC then $GPGGA (CRLF, *HH).
// Controls (set-control part-id=<id> name=<control> value=<n>):
//   fix    0..1    (default 1) 0 = no fix: RMC V/N, GGA quality 0, 00 sats, empty position
//   speed  0..200  km/h (default 0). RMC speed = km/h / 1.852 knots, 1 decimal
//   course 0..359  deg  (default 0). Position advances each second (flat earth)
//   sats   0..12   (default 8) satellites used, GGA field
//   silent 0..1    (default 0) 1 = emit nothing (time/position still advance)
// Start: 27.7172 N, 85.3240 E, 1400 m, HDOP 0.90, 2026-11-16 06:00:00 UTC.
// Output when fix=1:
//   $GPRMC,hhmmss.00,A,ddmm.mmmmm,N,dddmm.mmmmm,E,s.s,c.c,ddmmyy,,,A*HH
//   $GPGGA,hhmmss.00,ddmm.mmmmm,N,dddmm.mmmmm,E,1,08,0.90,1400.0,M,-41.0,M,,*HH
// No fix:
//   $GPRMC,hhmmss.00,V,,,,,,,ddmmyy,,,N*HH
//   $GPGGA,hhmmss.00,,,,,0,00,99.99,,,,,,*HH
// Output is queued if uart_write is busy and continued from write_done.
// Rebuild: wokwi-cli chip compile chips/neo6m-gps.chip.c -o chips/neo6m-gps.chip.wasm
#include "wokwi-api.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QCAP 1024
#define TXCAP 320

typedef struct {
  uart_dev_t uart;
  uint32_t fix, speed, course, sats, silent;
  double lat, lon; // degrees
  int y, mo, d, h, mi, s;
  uint8_t tx[TXCAP];
  uint32_t txlen;
  uint8_t q[QCAP];
  uint32_t qlen;
  int inflight;
} chip_t;

static void pump(chip_t *c) {
  if (c->inflight || c->qlen == 0) return;
  uint32_t n = c->qlen > TXCAP ? TXCAP : c->qlen;
  memcpy(c->tx, c->q, n);
  if (uart_write(c->uart, c->tx, n)) {
    c->inflight = 1;
    c->txlen = n;
    memmove(c->q, c->q + n, c->qlen - n);
    c->qlen -= n;
  } // else: stay queued, retried from write_done / next tick
}

static void on_write_done(void *user_data) {
  chip_t *c = (chip_t *)user_data;
  c->inflight = 0;
  pump(c);
}

static void enqueue(chip_t *c, const char *body) {
  char s[160];
  uint8_t cs = 0;
  for (const char *p = body; *p; p++) cs ^= (uint8_t)*p;
  int n = snprintf(s, sizeof s, "$%s*%02X\r\n", body, cs);
  if (n <= 0 || c->qlen + (uint32_t)n > QCAP) return; // drop if backed up
  memcpy(c->q + c->qlen, s, n);
  c->qlen += n;
}

static void fmt_coord(char *out, size_t cap, double deg, int degdigits) {
  long long m = (long long)llround(deg * 60.0 * 100000.0); // 1e-5 minutes
  long long dd = m / 6000000LL, rem = m % 6000000LL;
  snprintf(out, cap, "%0*d%02d.%05d", degdigits, (int)dd, (int)(rem / 100000), (int)(rem % 100000));
}

static int dim(int y, int m) {
  static const int t[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return (m == 2 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))) ? 29 : t[m - 1];
}

static void tick_time(chip_t *c) {
  if (++c->s < 60) return;
  c->s = 0;
  if (++c->mi < 60) return;
  c->mi = 0;
  if (++c->h < 24) return;
  c->h = 0;
  if (++c->d <= dim(c->y, c->mo)) return;
  c->d = 1;
  if (++c->mo <= 12) return;
  c->mo = 1;
  c->y++;
}

static void on_tick(void *user_data) {
  chip_t *c = (chip_t *)user_data;
  int fix = attr_read(c->fix) != 0;
  float kmh = attr_read_float(c->speed);
  float crs = attr_read_float(c->course);
  int sats = (int)attr_read_float(c->sats);
  if (sats < 0) sats = 0;
  if (sats > 12) sats = 12;

  char ts[16], ds[8];
  snprintf(ts, sizeof ts, "%02d%02d%02d.00", c->h, c->mi, c->s);
  snprintf(ds, sizeof ds, "%02d%02d%02d", c->d, c->mo, c->y % 100);

  if (!attr_read(c->silent)) {
    char body[150];
    if (fix) {
      char la[16], lo[16];
      fmt_coord(la, sizeof la, c->lat, 2);
      fmt_coord(lo, sizeof lo, c->lon, 3);
      double knots = kmh / 1.852;
      snprintf(body, sizeof body, "GPRMC,%s,A,%s,N,%s,E,%.1f,%.1f,%s,,,A", ts, la, lo, knots, (double)crs, ds);
      enqueue(c, body);
      snprintf(body, sizeof body, "GPGGA,%s,%s,N,%s,E,1,%02d,0.90,1400.0,M,-41.0,M,,", ts, la, lo, sats);
      enqueue(c, body);
    } else {
      snprintf(body, sizeof body, "GPRMC,%s,V,,,,,,,%s,,,N", ts, ds);
      enqueue(c, body);
      snprintf(body, sizeof body, "GPGGA,%s,,,,,0,00,99.99,,,,,,", ts);
      enqueue(c, body);
    }
    pump(c);
  }

  // advance state for the next second (flat earth, 1 s step)
  double v = kmh / 3.6; // m/s
  double rad = (double)crs * 3.14159265358979 / 180.0;
  c->lat += v * cos(rad) / 111320.0;
  c->lon += v * sin(rad) / (111320.0 * cos(c->lat * 3.14159265358979 / 180.0));
  tick_time(c);
}

void chip_init(void) {
  chip_t *c = calloc(1, sizeof(chip_t));
  c->fix = attr_init("fix", 1);
  c->speed = attr_init_float("speed", 0.0f);
  c->course = attr_init_float("course", 0.0f);
  c->sats = attr_init_float("sats", 8.0f);
  c->silent = attr_init("silent", 0);
  c->lat = 27.7172;
  c->lon = 85.3240;
  c->y = 2026; c->mo = 11; c->d = 16; c->h = 6;

  const uart_config_t cfg = {
    .tx = pin_init("TX", INPUT_PULLUP),
    .rx = pin_init("RX", INPUT),
    .baud_rate = 9600,
    .write_done = on_write_done,
    .user_data = c,
  };
  c->uart = uart_init(&cfg);

  const timer_config_t t = { .callback = on_tick, .user_data = c };
  timer_start(timer_init(&t), 1000000, true);
}
