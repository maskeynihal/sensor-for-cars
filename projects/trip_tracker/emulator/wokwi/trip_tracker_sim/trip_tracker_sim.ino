// =====================================================================
//  trip_tracker  --  GPS (NEO-6M) + accelerometer (GY-61/ADXL335) trip
//                    tracker with TFT and WiFi dashboard
// ---------------------------------------------------------------------
//  Board : ESP32-S3 DevKitC-1 (N16R8), FQBN esp32:esp32:esp32s3 (ADR 0013)
//          GPIO26-37 are flash/PSRAM on this module: do not use them.
//  Pins  : GPS TX -> GPIO18 (UART1 RX), GPS RX <- GPIO17 (UART1 TX), 9600 8N1
//          ACC X/Y/Z -> GPIO4/5/6 (ADC1, 11 dB, analogReadMilliVolts)
//          VSENSE (optional) -> GPIO7, 100k/10k divider (x11). Off: VSENSE_ENABLED
//          TFT ILI9488 3.5" 480x320 SPI (same panel as hj60_coolant, ADR 0010):
//            SCK=GPIO12 MOSI=GPIO11 (FSPI) CS=GPIO10 DC=GPIO9 RST=GPIO8
//            BL=GPIO13 (backlight). MISO not connected: SPI.begin() is called
//            with miso=-1 so GPIO13 (the S3's default FSPI MISO) stays a GPIO.
//            No I2C is used. A missing / dead TFT cannot be detected
//            (write-only bus), so status always reports tft=1.
//          STATUS_LED GPIO21, active HIGH (330 ohm)
//  Files : nmea.h (own NMEA parser, ADR 0014), accel.h (g, filter, level,
//          faults, events), trip.h (distance/stats/checkpoint blob),
//          dashboard.h (JSON + HTML page)
//  WiFi  : softAP "trip_tracker". WPA2 password per device: "tt-" + 8 hex of a
//          hash of the factory MAC (ESP.getEfuseMac()), printed on serial at
//          boot and shown on the TFT for 10 s. NOTE: the algorithm is public
//          and the AP's BSSID is derived from the same MAC, so treat the
//          default as weak and set your own with `wifi pass <8..63 chars>`.
//          http://192.168.4.1/ (page)  /api/status (JSON)
//          The web server runs in its own task on core 0 and serves a
//          snapshot copied under a mutex from loop() every 250 ms (and after
//          each serial command); loop() never blocks on a client.
//  GPS   : on first data (and whenever data returns after NO_DATA) sends
//          u-blox PUBX,40: GLL/VTG off, GSV/GSA on at 1 per fix on UART1 (RAM
//          only, so it is re-sent every boot). Stream: RMC + GGA + GSA + GSV
//          (3 parts for 9..12 sats) ~ 420 of 960 B/s at 9600 baud.
//  Sats  : GSV -> satellite table (complete groups only, GP/GN + GL), GSA ->
//          fix mode + used PRNs (nmea.h). Each is cleared 5 s after its last
//          complete group / sentence. heard = SNR > 0, strong = SNR >= 30 dB.
//  NVS   : Preferences namespace "trip": tumble cal (zx..gz, cal_ok), mount
//          level (lvl_p, lvl_r), WiFi password override (ap_pass), trip
//          checkpoint "trip" (one blob, version + CRC-16; every 60 s if
//          changed, and when the car stops). `trip reset` starts a new trip.
//  Watchdog: loop task on the 5 s task WDT (enableLoopWDT()).
//
//  GPS states (checked in this order):
//    NO_DATA  no good-checksum NMEA sentence for 3 s   TFT badge NO_DATA (red), LED fast
//    FIX      last good GGA (quality>0, sats>=4, HDOP<=5) with an RMC status A +
//             position, both <= 1.5 s old when paired, and that GGA <= 5 s old
//    STALE    had a fix, last good GGA older than 5 s (distance paused)
//    NO_FIX   sentences arrive, never fixed since boot  TFT badge NO_FIX (yellow) + SAT n, big sat bars
//  Accel states: UNCAL (nominal 1650 mV / 330 mV/g, events flagged uncal),
//    OK (tumble cal loaded), FAULT_RAIL (an axis <150 mV, >3150 mV or beyond
//    +-3.6 g for >200 ms), FAULT_RANGE (|g| outside 0.5..1.5 g for 5 s while
//    parked (GPS < 2 km/h) or without GPS speed). Faults: events off, readings
//    shown as --, recover after 2 s good. Rail has priority over range.
//  Mount level (`cal level`): pitch/roll from gravity, applied to X/Y/Z before
//    events, JSON, TFT and status. Yaw is not corrected.
//  max_g : peak |X| / |Y| held for 300 ms with Z plausible (trip.h), per trip.
//  Events (filtered g, vehicle frame, see accel.h): BRAKE ax<=-0.35 g 300 ms,
//    ACCEL ax>=+0.30 g 300 ms, CORNER_L/R |ay|>=0.40 g 500 ms; hysteresis,
//    3 s lockout per type, GPS speed gate when FIX (15/5/20 km/h), no gate and
//    flag nogps otherwise. Only while |az-1| <= 0.25 g (else aborted silently,
//    e.g. supply sag on crank). Longer than 5 s = dropped (not counted), re-armed
//    after release. Suppressed during a cal capture and 3 s after any cal command.
//  LED   : toggles every 1 s; every 200 ms when GPS NO_DATA or ACC FAULT_*.
//
//  Console: raw sensor line (default ON, 2 Hz, `raw` commands), optional NMEA
//    echo (`nmea on`) and the TFT mirror (default ON, `tft mirror`); all
//    persisted in NVS (raw_on, raw_hz, nmea_echo, tft_mir).
//
//  TFT screen (design grid 480x320 landscape, rotation 1; X()/Y() scale it to
//    the panel, so on the 480x320 ILI9488 the coordinates are 1:1). Default
//    Adafruit GFX 6x8 font only, text wrap off. Dark background; each widget
//    is redrawn (fillRect its box, then text) only when its text or colour
//    changed, checked every 250 ms (max 4 Hz per widget). Boxes x,y,w,h, size:
//      top-left box 8,8,228,120 has two layouts:
//      a) NO_DATA / FIX / STALE:
//      speed      8,16,156,64   size 8  "%3.0f" (FIX white, STALE orange) or " --" grey
//      "km/h"     text at 168,64 size 2
//      sat strip  8,84,228,44   bars base y=117, 30 px = 50 dB, labels y=120
//      b) NO_FIX (searching): the speed is replaced by
//      sat summary 8,8,228,18   size 2 "SAT <heard>/<view> best <n>dB" | "... best --"
//                               | "SAT -- no GSV data" grey (no / expired table)
//      sat bars   8,28,228,100  bars base y=116, 80 px = 50 dB, labels y=119
//      Bars: up to 12 (the best 12 when more: used, then SNR), sorted by PRN,
//        slot i at x = 8 + 19 i (19 px), bar x+3 w 13; height = SNR 0..50 dB
//        (min 3 px stub). Colours: green used in fix (GSA), blue >= 30 dB,
//        orange heard < 30 dB, grey stub in view not heard. One solid line
//        (C_LINE) at 30 dB, drawn while there is a bar. PRN labels size 1 grey,
//        centred under each bar. Only changed bars / labels are redrawn (bar
//        column clear + line segment + bar = 3 ops), at most once per second;
//        a layout switch clears 8,8,228,120 and redraws at once.
//      GPS badge  240,8,120,28  size 2 text at +6,+6: NO_DATA red, NO_FIX yellow,
//                                       FIX green, STALE orange
//      sats/hdop  240,44,232,18 size 2 "SAT 8 HDOP 0.9"
//      heading    240,66,232,18 size 2 "HDG 090 E" | "HDG --"
//      lat / lon  240,88 / 240,110 (232x18) size 2 "LAT +27.717200" | "LAT --"
//      divider    line y=134 full width
//      g-ball     ring centre 72,204 r=56 (= 1 g) + crosshair; dot r=6 at
//                 x = cx - lat_g*r (left turn = left), y = cy - lon_g*r
//                 (accelerating = up), clamped to the ring; no dot when the
//                 reading is -- (fault / not seeded). Dot cyan, yellow if UNCAL.
//      g numbers  150,146 / 150,170 (186x18) size 2 "G LON +0.12" "G LAT -0.05"
//      acc state  150,194,186,18 size 2 "ACC OK" green | UNCAL yellow | FAULT_* red
//      distance   342,146,138,18 size 2 "12.3 km"
//      max speed  342,170,138,18 size 2 "MAX 88km/h"
//      events     150,222,330,18 size 2 "EVENTS B0 A0 L0 R0"
//      last event 150,246,330,18 size 2 last event text (yellow) | "no events yet" grey
//                                 | "last event before reboot" grey (counts restored from the
//                                 checkpoint, no event yet this boot; the text is not persisted)
//      status bar 0,270,480,50 dark blue (static), size 2 text:
//        276: "WiFi trip_tracker 192.168.4.1" | "WiFi down, retry 60 s"  (8,276,384,18)
//        276: chip temp "41.0C" (396,276,80,18)
//        298: "PW <password>" for 10 s after the AP comes up, then "clients=<n>" (8,298,464,18)
//    Text longer than its box is cut to fit (box width / (6 * size) chars).
//    Mirror bandwidth (native tests, 10 s averages): driving with raw 20 Hz and
//    no GSV ~0.8 KB/s tft; FIX with 12 jittering sats ~1.4 KB/s tft, ~5.9 KB/s
//    all serial; NO_FIX with 12 jittering sats ~0.9 KB/s. `tft sync` burst
//    with 12 bars ~1.8 KB (fits the 4 KB serial TX buffer).
//
//  TFT mirror (`tft mirror on`, default): every drawing op is also printed as
//    one line so a laptop can replay it on a 480x320 canvas. Coordinates are
//    final panel pixels (Wokwi's ILI9341 is 320x240, so the sim's are scaled).
//    Colours are RGB565 as 4 lowercase hex digits. Ops only happen on change.
//      tft F <c>                              fillScreen
//      tft R <x> <y> <w> <h> <c>              fillRect
//      tft r <x> <y> <w> <h> <c>              drawRect
//      tft L <x0> <y0> <x1> <y1> <c>          drawLine (also H/V lines)
//      tft C <x> <y> <r> <c>                  drawCircle
//      tft c <x> <y> <r> <c>                  fillCircle
//      tft T <x> <y> <sx> <sy> <fg> <bg|-> <text>
//                                             setCursor/setTextSize(sx,sy)/
//                                             setTextColor(fg[,bg])/print;
//                                             '-' = transparent; text = rest of
//                                             the line after ONE space (may start
//                                             with spaces), max 40 chars, ASCII
//
//  Serial log @ 115200 (one line each; tests assert on these):
//    wifi ap trip_tracker 192.168.4.1 pass=<pw>  | wifi ap failed, retry 60 s
//    wifi clients <n>                           (stations on the AP changed; checked every 1 s)
//    web task failed                            (xTaskCreatePinnedToCore failed)
//    cal nominal                               | cal loaded zx=1650 gx=330 zy=1650 gy=330 zz=1650 gz=330
//    level loaded pitch=<+d.d> roll=<+d.d>      (only when a mount level is stored)
//    trip restored dist_m=1234 max_kmh=88.0 events=3 | trip restore failed, starting fresh
//    chip temp=41.0C                            (boot, then every 60 s)
//    trip_tracker boot ok reset=<poweron|sw|panic|int_wdt|task_wdt|wdt|brownout|deepsleep|ext|other>
//    heartbeat <s>                              (every 1 s)
//    gps cfg sent                               (PUBX,40 GLL/VTG off, GSV/GSA on, written to the GPS)
//    gps <OLD> -> <NEW> sats=<n> hdop=<x.x|-->  e.g. gps NO_DATA -> NO_FIX sats=0 hdop=--
//                                                    gps NO_FIX -> FIX sats=8 hdop=0.9
//                                                    gps FIX -> STALE sats=0 hdop=--
//    fix lat=27.717200 lon=85.324000 kmh=<48.6|--> crs=<90|--> sats=8   (every 1 s while FIX)
//    sat view=<n> heard=<n> strong=<n> best=<dB|--> mode=<1|2|3|--> used=<n> list=<prn>:<snr|->[,...]|--
//                                               (checked every 1 s, printed only when it changed;
//                                               not at boot. view = GSV "in view" sum, list = table
//                                               sorted by PRN, - = not heard, mode/used from GSA,
//                                               -- = none / expired. e.g.
//                                               sat view=11 heard=5 strong=3 best=46 mode=1 used=0 list=1:46,2:-,12:29)
//    acc <OLD> -> <NEW>                         e.g. acc UNCAL -> OK, acc FAULT_RANGE -> OK
//    acc <OLD> -> FAULT_RAIL axis=<x|y|z> mv=<mV>
//    acc <OLD> -> FAULT_RANGE mag=<g.gg>
//    event <BRAKE|ACCEL|CORNER_L|CORNER_R> g=<+0.00> ms=<dur> kmh=<v|--> flags=<none|uncal|nogps|uncal,nogps>
//    event <TYPE> dropped ms>5000
//    trip checkpoint dist_m=<m> max_kmh=<v> events=<n>
//    trip reset
//    supply <V>                                 (VSENSE_ENABLED only, on change > 0.2 V)
//    raw t=<ms> mvx=<mV> mvy=<mV> mvz=<mV> gx=<+0.000> gy=<+0.000> gz=<+0.000> lon=<+0.000> lat=<+0.000>
//        gps=<STATE> sats=<n> hdop=<x.x|--> lat_deg=<d.dddddd|--> lon_deg=<d.dddddd|--> kmh=<x.x|-->
//        crs=<deg|--> alt=<m|--> utc=<hhmmss|--> wifi=<0|1> cli=<n> view=<n> heard=<n>
//                                                   (ONE line, fixed key order, every 1/hz s)
//        mv = raw ADC mV; gx/gy/gz = this sample, calibrated + level-corrected (unfiltered);
//        lon/lat = filtered longitudinal/lateral g the event detector uses; GPS fields are the
//        parser's last decoded values (not gated by FIX). -- = unknown / faulted sample.
//        wifi = AP up, cli = stations connected (last 1 s check). view/heard as in the sat line.
//    nmea <$sentence*HH>                        (nmea on: every good-checksum GPS line)
//    nmea! <$sentence...>                       (nmea on: bad / missing checksum line)
//    tft <op> ...                               (tft mirror on: see TFT mirror above)
//  Serial commands (line, 115200, max 80 chars; longer -> "command too long (max 80)"):
//    status          one status line:
//                    status gps= sats= hdop= kmh= acc= x= y= z= dist_m= max_kmh= brake= accel=
//                    corner_l= corner_r= nmea_ok= nmea_bad= nmea_malformed= wifi= tft=
//                    mvx= mvy= mvz= pitch= roll= clients=  (raw mV, mount level deg; -- = none)
//                    tft= is always 1: the write-only SPI TFT cannot be detected
//                    (was oled=, 1 when the SSD1306 ACKed on I2C)
//    cal             print the calibration guide
//    cal x+|x-|y+|y-|z+|z-   capture 2 s average in that position
//                            -> cal <pos> capturing 2 s, keep still
//                            -> cal <pos> mv=<x>,<y>,<z>  | cal <pos> reject fault
//    cal save        -> cal tumble ok zx= gx= zy= gy= zz= gz=  | cal tumble reject <why>
//    cal clear       -> cal cleared (back to nominal, UNCAL)
//    cal level       5 s capture, car parked on level ground
//                    -> cal level capturing 5 s, keep still
//                    -> cal level ok pitch=<+d.d> roll=<+d.d>
//                     | cal level reject <fault|moving|mag=<g.gg>|tilt>
//    cal level clear -> cal level cleared
//                    (any capture while one runs -> cal busy)
//    trip reset
//    wifi            -> wifi ap trip_tracker 192.168.4.1 pass=<pw> clients=<n> up=1
//                     | wifi ap trip_tracker ip=-- pass=<pw> clients=0 up=0   (AP failed, in retry)
//    wifi pass <pw>  8..63 printable chars -> wifi pass set (+ wifi ap ... line)
//                    | wifi pass reject len=<n> (8..63) | wifi pass reject chars
//    wifi pass clear -> wifi pass cleared (back to the per-device default)
//    raw on | raw off | raw <1..20>   -> raw on hz=<n> | raw off | raw reject hz=<arg> (1..20)
//    nmea on | nmea off               -> nmea echo on | nmea echo off
//    tft mirror on | tft mirror off   -> tft mirror on | tft mirror off  (persisted;
//                                        the TFT keeps drawing either way)
//    tft sync        redraw the whole screen (tft F + every widget, mirrored when
//                    on, so a dashboard that just connected gets all of it) -> tft sync
// =====================================================================

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <DIYables_TFT_SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <math.h>
#include <string.h>
#include "nmea.h"
#include "accel.h"
#include "trip.h"
#include "dashboard.h"

// ---- pins ----
#define GPS_RX_PIN   18   // ESP32 RX <- GPS TX
#define GPS_TX_PIN   17   // ESP32 TX -> GPS RX
#define ACC_X_PIN     4
#define ACC_Y_PIN     5
#define ACC_Z_PIN     6
#define VSENSE_PIN    7
#define TFT_SCK      12   // FSPI default
#define TFT_MOSI     11   // FSPI default
#define TFT_CS       10
#define TFT_DC        9
#define TFT_RST       8
#define TFT_BL       13   // backlight (not 18: that is GPS RX)
#define STATUS_LED   21

// ---- options ----
const bool VSENSE_ENABLED = false;  // true only when the GPIO7 divider is fitted
#define VSENSE_RATIO     11.0f      // (100k + 10k) / 10k
#define VSENSE_DIODE_V   0.0f       // add D1 drop here once measured
#define VSENSE_MIN_V     3.0f       // outside = not fitted / fault -> shown as --
#define VSENSE_MAX_V     30.0f
#define VSENSE_LOG_STEP  0.2f
#define VSENSE_SAG_V     9.0f       // below this for VSENSE_SAG_MS after being above
#define VSENSE_HIGH_V    11.0f      //   this -> checkpoint now (ignition off)
#define VSENSE_SAG_MS    50

// ---- WiFi / web ----
#define AP_SSID          "trip_tracker"
#define AP_PASS_MIN      8          // WPA2 passphrase limits
#define AP_PASS_MAX      63
#define WIFI_RETRY_MS    60000UL
#define WIFI_CLIENTS_MS  1000UL     // station count poll period
#define WEB_SNAPSHOT_MS  250UL      // loop() -> web task snapshot period
#define WEB_TASK_CORE    0          // WiFi runs on core 0 too; loop() is on core 1
#define WEB_TASK_STACK   8192       // vsnprintf("%f") is stack-hungry
#define WEB_TASK_PRIO    1
#define WEB_POLL_MS      2          // web task sleeps this long per pass (feeds IDLE0 / task WDT)
#define WEB_LOCK_MS      50         // web task waits this long for the snapshot mutex, else 503

// ---- display ----
#define TFT_MS        250UL         // widget check period: at most 4 redraws/s per widget
#define TFT_PASS_MS   10000UL       // WiFi password shown this long after the AP comes up
#define TFT_TEXT_MAX  40            // chars per text op (widest box holds 38)
#define TFT_LINE_MAX  96            // one mirror line ("tft T ..." + 40 chars < 80)
#define TFT_MIRROR_DEFAULT true
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
const uint16_t C_BG = RGB565(0, 0, 0);
const uint16_t C_FG = RGB565(255, 255, 255);
const uint16_t C_DIM = RGB565(120, 120, 120);
const uint16_t C_LINE = RGB565(70, 70, 90);
const uint16_t C_BAR = RGB565(16, 24, 56);
const uint16_t C_GREEN = RGB565(0, 220, 0);
const uint16_t C_YELLOW = RGB565(255, 220, 0);
const uint16_t C_ORANGE = RGB565(255, 140, 0);
const uint16_t C_RED = RGB565(230, 30, 30);
const uint16_t C_CYAN = RGB565(0, 220, 255);
const uint16_t C_BLUE = RGB565(40, 120, 255);
const uint16_t C_STUB = RGB565(90, 90, 90);

// ---- GPS ----
#define GPS_BAUD          9600
#define GPS_RX_BUF        4096      // ~4 s of NMEA at 960 B/s: covers NVS/flash and WiFi stalls of loop()
#define GPS_TX_BUF        256       // PUBX config (4 x 30 B) is queued, never blocks
#define GPS_NO_DATA_MS    3000UL
#define GPS_STALE_MS      5000UL
#define GPS_PAIR_MS       1500UL    // RMC and GGA must both be this fresh to make a fix
#define GPS_MIN_SATS      4
#define GPS_MAX_HDOP      5.0f
#define SAT_LOG_MS        1000UL    // "sat" line: checked this often, printed only when it changed
#define SAT_LINE_MAX      288       // 24 x "255:99," + head ~ 240 B
#define SAT_STRONG_DB     30        // "strong" and the line on the bars
#define SAT_DB_MAX        50        // full bar height

// ---- timing ----
#define FIX_LOG_MS        1000UL
#define HEARTBEAT_MS      1000UL
#define LED_SLOW_MS       1000UL
#define LED_FAST_MS       200UL
#define CHECKPOINT_MS     60000UL
#define CHECKPOINT_MIN_MS 10000UL   // at most one "stopped" checkpoint per 10 s
#define TEMP_LOG_MS       60000UL
#define VSENSE_MS         25UL
#define CAL_QUIET_MS      3000UL    // no events this long after any cal command

#define CMD_MAX 80

// ---- console streams ----
#define SERIAL_TX_BUF     4096      // raw at 20 Hz is ~5 KB/s against 11.5 KB/s at 115200: never blocks
#define RAW_HZ_DEFAULT    2
#define RAW_HZ_MAX        20
#define RAW_LINE_MAX      320

enum GpsState { GPS_NO_DATA, GPS_NO_FIX, GPS_FIX, GPS_STALE };
enum AccState { ACC_UNCAL, ACC_OK, ACC_FAULT_RAIL, ACC_FAULT_RANGE };
enum CalPos { CAL_XP, CAL_XN, CAL_YP, CAL_YN, CAL_ZP, CAL_ZN, CAL_POSITIONS };
const char *const CAL_POS_NAMES[CAL_POSITIONS] = {"x+", "x-", "y+", "y-", "z+", "z-"};

// satellites (GSV table + GSA), for the "sat" line, raw line and TFT bars
struct SatRow { uint8_t prn; int8_t snr; bool used; };
struct SatSummary {
  uint8_t view = 0, heard = 0, strong = 0, used = 0, n = 0;
  int best = -1;            // highest SNR heard, -1 = none
  int mode = 0;             // GSA 1/2/3, 0 = unknown
  bool valid = false;       // any system has a (non-expired) GSV table
  SatRow row[NMEA_SAT_MAX]; // sorted by PRN
};
struct SatGeom { int areaY, areaH, base, h, lblY; };  // TFT bars layout, design units
enum SatMode : uint8_t { SATM_NONE, SATM_BIG, SATM_SMALL };
struct SatSlot { uint8_t prn; int16_t h; uint16_t c; bool valid; };  // what a bar slot shows

DIYables_ILI9488_SPI tft(320, 480, TFT_CS, TFT_DC, TFT_RST);
WebServer server(80);
Preferences prefs;

// ---- GPS ----
NmeaParser nmea;
GpsState gpsState = GPS_NO_DATA;
bool anySentence = false, everFix = false;
unsigned long lastSentenceMs = 0, lastFixMs = 0, lastFixLogMs = 0;
bool rmcOk = false, ggaGood = false;  // last RMC: status A + position; last GGA: good fix
unsigned long lastRmcMs = 0, lastGgaMs = 0;
double gpsLat = NAN, gpsLon = NAN;   // last RMC with status A and a position
float gpsKmh = NAN, gpsCourse = NAN;

// ---- accel ----
AccelCal cal;
AccelLevel level;
AccState accState = ACC_UNCAL;
AccelHealth accHealth;
AccelRange accRange;
EvtChannel evt[EVT_TYPES];
float accMv[3] = {NAN, NAN, NAN};
float accG[3] = {NAN, NAN, NAN};     // filtered, vehicle frame (level applied)
bool lpfSeeded = false;
const uint8_t ACC_PINS[3] = {ACC_X_PIN, ACC_Y_PIN, ACC_Z_PIN};

// ---- tumble / level capture ----
int capPos = -1;
unsigned long capStart = 0;
double capSum[3];
long capN = 0;
float capMv[CAL_POSITIONS][3];
bool capHave[CAL_POSITIONS];
bool lvlCap = false;
unsigned long lvlStart = 0;
double lvlSum[3], lvlSq[3];
long lvlN = 0;
bool calCmdSeen = false;
unsigned long lastCalCmdMs = 0;

// ---- trip ----
Trip trip;
PeakHold peakHold;
bool tripDirty = false, wasMoving = false;
char lastEvent[48] = "";

// ---- WiFi / web ----
char apPass[AP_PASS_MAX + 1] = "";
bool apPassCustom = false;
bool wifiUp = false, serverStarted = false, webTaskStarted = false;
unsigned long passShownMs = 0;
uint8_t wifiClients = 0;             // stations on the AP at the last poll
bool passShowing = false;
struct WebShared {
  StatusSnapshot s;      // s.lastEvent is not valid here (points into loop() memory); use lastEvent
  char lastEvent[48];
};
WebShared webShared;                 // guarded by webMutex
SemaphoreHandle_t webMutex = nullptr;
char jsonBuf[STATUS_JSON_MAX];       // web task only

// ---- console streams ----
bool rawOn = true, nmeaEcho = false, tftMirror = TFT_MIRROR_DEFAULT;
uint8_t rawHz = RAW_HZ_DEFAULT;
float accRawG[3] = {NAN, NAN, NAN};  // last sample, calibrated + level-corrected, unfiltered
char echoBuf[NMEA_MAX_LEN + 2];
uint8_t echoLen = 0;
bool echoIn = false;

// ---- misc ----
float supplyV = NAN, supplyLogged = NAN, supplyHighV = NAN;
unsigned long supplySagSince = 0;
bool supplySagging = false;
char cmdBuf[CMD_MAX + 1];
uint8_t cmdLen = 0;
bool cmdOverflow = false;
bool ledOn = false;
float chipTempC = NAN;
unsigned long lastAccMs = 0, lastTftMs = 0, lastBeatMs = 0, lastLedMs = 0, lastCheckpointMs = 0,
              lastCheckpointWriteMs = 0, lastWifiTryMs = 0, lastTempMs = 0, lastSupplyMs = 0, lastPublishMs = 0,
              lastRawMs = 0, lastClientsMs = 0, lastSatLogMs = 0, lastSatDrawMs = 0;

// ===================================================================
//  Names / small helpers
// ===================================================================
const char *gpsName(GpsState s) {
  switch (s) {
    case GPS_NO_DATA: return "NO_DATA";
    case GPS_NO_FIX: return "NO_FIX";
    case GPS_FIX: return "FIX";
    default: return "STALE";
  }
}

const char *accName(AccState s) {
  switch (s) {
    case ACC_UNCAL: return "UNCAL";
    case ACC_OK: return "OK";
    case ACC_FAULT_RAIL: return "FAULT_RAIL";
    default: return "FAULT_RANGE";
  }
}

const char *resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_SW: return "sw";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_EXT: return "ext";
    default: return "other";
  }
}

bool accFaulted() { return accState == ACC_FAULT_RAIL || accState == ACC_FAULT_RANGE; }
AccState accHealthyState() { return cal.valid ? ACC_OK : ACC_UNCAL; }
// Single source of truth for the accel state: rail beats range beats healthy.
AccState accTargetState() {
  if (accHealth.faulted) return ACC_FAULT_RAIL;
  if (accRange.faulted) return ACC_FAULT_RANGE;
  return accHealthyState();
}

bool calBusy() { return capPos >= 0 || lvlCap; }

// Angle for printing: never "-0.0".
float tidyDeg(float d) { return fabsf(d) < 0.05f ? 0.0f : d; }

void printHdop(float h) {
  if (isnan(h)) Serial.print("--");
  else Serial.printf("%.1f", h);
}

// ===================================================================
//  WiFi password
// ===================================================================
// Per-device default: "tt-" + 8 hex of FNV-1a(factory MAC bytes, SSID).
void defaultApPass(char *out, size_t n) {
  uint64_t mac = ESP.getEfuseMac();
  uint32_t h = 2166136261UL;
  for (int i = 0; i < 6; i++) { h ^= (uint8_t)(mac >> (8 * i)); h *= 16777619UL; }
  for (const char *p = AP_SSID; *p; p++) { h ^= (uint8_t)*p; h *= 16777619UL; }
  snprintf(out, n, "tt-%08lx", (unsigned long)h);
}

// 0 = ok, 1 = bad length, 2 = bad characters
int apPassCheck(const char *p) {
  size_t n = strlen(p);
  if (n < AP_PASS_MIN || n > AP_PASS_MAX) return 1;
  for (size_t i = 0; i < n; i++)
    if (p[i] < 0x20 || p[i] > 0x7e) return 2;
  return 0;
}

void loadApPass() {
  defaultApPass(apPass, sizeof apPass);
  apPassCustom = false;
  if (!prefs.begin("trip", true)) return;
  if (prefs.isKey("ap_pass")) {
    char p[AP_PASS_MAX + 2];
    size_t n = prefs.getString("ap_pass", p, sizeof p);
    if (n > 0 && apPassCheck(p) == 0) {
      strncpy(apPass, p, sizeof apPass - 1);
      apPass[sizeof apPass - 1] = 0;
      apPassCustom = true;
    }
  }
  prefs.end();
}

// ===================================================================
//  NVS
// ===================================================================
void loadConsole() {
  rawOn = true;
  rawHz = RAW_HZ_DEFAULT;
  nmeaEcho = false;
  tftMirror = TFT_MIRROR_DEFAULT;
  if (!prefs.begin("trip", true)) return;
  rawOn = prefs.getBool("raw_on", true);
  uint8_t hz = prefs.getUChar("raw_hz", RAW_HZ_DEFAULT);
  if (hz >= 1 && hz <= RAW_HZ_MAX) rawHz = hz;
  nmeaEcho = prefs.getBool("nmea_echo", false);
  tftMirror = prefs.getBool("tft_mir", TFT_MIRROR_DEFAULT);
  prefs.end();
}

void saveConsole() {
  if (!prefs.begin("trip", false)) return;
  prefs.putBool("raw_on", rawOn);
  prefs.putUChar("raw_hz", rawHz);
  prefs.putBool("nmea_echo", nmeaEcho);
  prefs.putBool("tft_mir", tftMirror);
  prefs.end();
}

void loadCal() {
  accelCalNominal(cal);
  if (!prefs.begin("trip", true)) { Serial.println("cal nominal"); return; }
  if (prefs.getBool("cal_ok", false)) {
    const char *zk[3] = {"zx", "zy", "zz"}, *gk[3] = {"gx", "gy", "gz"};
    AccelCal c;
    c.valid = true;
    for (int i = 0; i < 3; i++) {
      c.zeroMv[i] = prefs.getFloat(zk[i], NAN);
      c.mvPerG[i] = prefs.getFloat(gk[i], NAN);
      if (!(c.mvPerG[i] >= ACC_CAL_GAIN_MIN && c.mvPerG[i] <= ACC_CAL_GAIN_MAX) || isnan(c.zeroMv[i])) c.valid = false;
    }
    if (c.valid) cal = c;
  }
  prefs.end();
  if (cal.valid)
    Serial.printf("cal loaded zx=%.0f gx=%.0f zy=%.0f gy=%.0f zz=%.0f gz=%.0f\r\n", cal.zeroMv[0], cal.mvPerG[0],
                  cal.zeroMv[1], cal.mvPerG[1], cal.zeroMv[2], cal.mvPerG[2]);
  else
    Serial.println("cal nominal");
}

void saveCal() {
  if (!prefs.begin("trip", false)) return;
  prefs.putFloat("zx", cal.zeroMv[0]); prefs.putFloat("gx", cal.mvPerG[0]);
  prefs.putFloat("zy", cal.zeroMv[1]); prefs.putFloat("gy", cal.mvPerG[1]);
  prefs.putFloat("zz", cal.zeroMv[2]); prefs.putFloat("gz", cal.mvPerG[2]);
  prefs.putBool("cal_ok", true);
  prefs.end();
}

void clearCalNvs() {
  if (!prefs.begin("trip", false)) return;
  prefs.remove("cal_ok");
  prefs.end();
}

void loadLevel() {
  accelLevelClear(level);
  if (!prefs.begin("trip", true)) return;
  float p = prefs.getFloat("lvl_p", NAN), r = prefs.getFloat("lvl_r", NAN);
  prefs.end();
  if (!(fabsf(p) <= ACC_LEVEL_MAX_DEG) || !(fabsf(r) <= ACC_LEVEL_MAX_DEG)) return;  // none / NaN / corrupt
  accelLevelSet(level, p, r);
  Serial.printf("level loaded pitch=%+.1f roll=%+.1f\r\n", tidyDeg(p), tidyDeg(r));
}

void loadTrip() {
  tripReset(trip);
  if (!prefs.begin("trip", true)) return;
  if (prefs.isKey("trip")) {
    TripCkpt k;
    bool ok = prefs.getBytesLength("trip") == sizeof k && prefs.getBytes("trip", &k, sizeof k) == sizeof k &&
              tripFromCkpt(k, trip);
    if (ok)
      Serial.printf("trip restored dist_m=%.0f max_kmh=%.1f events=%lu\r\n", trip.distM, trip.maxKmh,
                    (unsigned long)tripEventTotal(trip));
    else {
      tripReset(trip);
      Serial.println("trip restore failed, starting fresh");
    }
  }
  prefs.end();
}

void checkpointTrip(unsigned long now) {
  lastCheckpointWriteMs = now;
  if (!prefs.begin("trip", false)) return;
  TripCkpt k;
  tripToCkpt(trip, k);
  prefs.putBytes("trip", &k, sizeof k);  // one write: never half old, half new
  prefs.end();
  tripDirty = false;
  Serial.printf("trip checkpoint dist_m=%.0f max_kmh=%.1f events=%lu\r\n", trip.distM, trip.maxKmh,
                (unsigned long)tripEventTotal(trip));
}

void resetTrip() {
  tripReset(trip);
  peakHoldReset(peakHold);
  lastEvent[0] = 0;
  if (prefs.begin("trip", false)) {
    prefs.remove("trip");
    prefs.end();
  }
  tripDirty = false;
  Serial.println("trip reset");
}

// ===================================================================
//  GPS
// ===================================================================
// u-blox PUBX,40 (set NMEA message rate per port): msgId, rddc, rus1, rus2, rusb, rspi, reserved.
// GLL/VTG: all zero = off on every port. GSV/GSA: once per fix on UART1 (the port wired to us),
// off elsewhere -- sent explicitly, because a GPS that stayed powered across an ESP32 reset keeps
// whatever an older firmware set. Not saved to BBR/flash, so sent again on every boot.
void sendGpsConfig() {
  static const char *const CFG[] = {"GLL,0,0,0,0,0,0", "VTG,0,0,0,0,0,0", "GSV,0,1,0,0,0,0", "GSA,0,1,0,0,0,0"};
  for (const char *m : CFG) {
    char body[40];
    snprintf(body, sizeof body, "PUBX,40,%s", m);
    uint8_t cs = 0;
    for (const char *c = body; *c; c++) cs ^= (uint8_t)*c;
    Serial1.printf("$%s*%02X\r\n", body, cs);
  }
  Serial.println("gps cfg sent");
}

void setGpsState(GpsState next) {
  if (next == gpsState) return;
  Serial.printf("gps %s -> %s sats=%d hdop=", gpsName(gpsState), gpsName(next), nmea.data.sats);
  printHdop(nmea.data.hdop);
  Serial.println();
  if (gpsState == GPS_FIX) tripPause(trip);  // distance paused until the next FIX
  bool resumed = (gpsState == GPS_NO_DATA);
  gpsState = next;
  if (resumed) sendGpsConfig();  // GPS is talking (first time, or after a power cycle / unplug)
}

void evaluateGps(unsigned long now) {
  GpsState next;
  if (!anySentence || now - lastSentenceMs > GPS_NO_DATA_MS) next = GPS_NO_DATA;
  else if (everFix && now - lastFixMs <= GPS_STALE_MS) next = GPS_FIX;
  else if (everFix) next = GPS_STALE;
  else next = GPS_NO_FIX;
  setGpsState(next);
}

bool ggaQualifies() {
  const NmeaData &d = nmea.data;
  return d.quality > 0 && d.sats >= GPS_MIN_SATS && !isnan(d.hdop) && d.hdop <= GPS_MAX_HDOP;
}

void onSentence(NmeaSentence type, unsigned long now) {
  anySentence = true;
  lastSentenceMs = now;
  const NmeaData &d = nmea.data;
  if (type == NMEA_RMC) {
    lastRmcMs = now;
    rmcOk = d.rmcActive && d.posValid;
    if (rmcOk) {
      gpsLat = d.lat;
      gpsLon = d.lon;
      gpsKmh = d.kmh;
      gpsCourse = d.courseDeg;
    }
  } else if (type == NMEA_GGA) {
    lastGgaMs = now;
    ggaGood = ggaQualifies();
  }
  // A fix needs a good GGA and an active RMC, both recent. Its age is the GGA's:
  // an RMC-only stream (or GGA-only) cannot keep the fix alive.
  if ((type == NMEA_RMC || type == NMEA_GGA) && ggaGood && rmcOk && now - lastGgaMs <= GPS_PAIR_MS &&
      now - lastRmcMs <= GPS_PAIR_MS) {
    lastFixMs = lastGgaMs;
    everFix = true;
  }
  evaluateGps(now);
  if (type == NMEA_RMC && gpsState == GPS_FIX && rmcOk) {
    float before = trip.maxKmh;
    double added = tripAddFix(trip, gpsLat, gpsLon, gpsKmh, now);
    if (added > 0 || trip.maxKmh != before) tripDirty = true;
    bool moving = !isnan(gpsKmh) && gpsKmh > TRIP_MIN_KMH;
    if (wasMoving && !moving && tripDirty && now - lastCheckpointWriteMs >= CHECKPOINT_MIN_MS) checkpointTrip(now);
    wasMoving = moving;
  }
}

// nmea on: keep our own copy of the line (the parser splits its buffer in place)
// and echo it once the parser has judged it (good / bad checksum counters).
void echoNmea(char c, unsigned long goodBefore, unsigned long badBefore) {
  if (c == '$') { echoIn = true; echoLen = 0; }
  if (!echoIn) return;
  if (c == '\r' || c == '\n') {
    echoIn = false;
    echoBuf[echoLen] = 0;
    if (nmea.good != goodBefore) { Serial.print("nmea "); Serial.println(echoBuf); }
    else if (nmea.badChecksum != badBefore) { Serial.print("nmea! "); Serial.println(echoBuf); }
    return;  // overflow / empty lines: counted by the parser, not echoed
  }
  if (echoLen < sizeof echoBuf - 1) echoBuf[echoLen++] = c;
}

// ---- satellites (GSV table + GSA), for the "sat" line, raw line and TFT ----
void satSummary(SatSummary &s) {
  const NmeaData &d = nmea.data;
  s = SatSummary();
  for (int k = 0; k < NMEA_SAT_SYS; k++) { s.view += d.satView[k]; s.valid |= d.satValid[k]; }
  s.mode = d.gsaMode;
  s.used = d.gsaUsedN;
  for (uint8_t i = 0; i < d.satN; i++) {
    SatRow r = {d.sat[i].prn, d.sat[i].snr, nmeaGsaUses(d, d.sat[i].prn)};
    if (r.snr > 0) s.heard++;
    if (r.snr >= SAT_STRONG_DB) s.strong++;
    if (r.snr > s.best && r.snr > 0) s.best = r.snr;
    uint8_t j = s.n++;
    while (j > 0 && s.row[j - 1].prn > r.prn) { s.row[j] = s.row[j - 1]; j--; }  // insertion sort by PRN
    s.row[j] = r;
  }
}

// "sat view=.. heard=.. strong=.. best=.. mode=.. used=.. list=prn:snr,..." (no CRLF)
void satLineBuild(char *b, size_t cap) {
  SatSummary s;
  satSummary(s);
  size_t n = (size_t)snprintf(b, cap, "sat view=%u heard=%u strong=%u best=", s.view, s.heard, s.strong);
  int k = s.best > 0 ? snprintf(b + n, cap - n, "%d", s.best) : snprintf(b + n, cap - n, "--");
  if (k > 0) n += (size_t)k;
  k = s.mode ? snprintf(b + n, cap - n, " mode=%d used=%u list=", s.mode, s.used)
             : snprintf(b + n, cap - n, " mode=-- used=%u list=", s.used);
  if (k > 0) n += (size_t)k;
  if (s.n == 0 && n < cap) { k = snprintf(b + n, cap - n, "--"); if (k > 0) n += (size_t)k; }
  for (uint8_t i = 0; i < s.n && n < cap; i++) {
    k = s.row[i].snr > 0 ? snprintf(b + n, cap - n, "%s%u:%d", i ? "," : "", s.row[i].prn, s.row[i].snr)
                         : snprintf(b + n, cap - n, "%s%u:-", i ? "," : "", s.row[i].prn);
    if (k > 0) n += (size_t)k;
  }
}

char satLine[SAT_LINE_MAX], satLogged[SAT_LINE_MAX];

void serviceSatLog(unsigned long now) {
  if (now - lastSatLogMs < SAT_LOG_MS) return;
  lastSatLogMs = now;
  satLineBuild(satLine, sizeof satLine);
  if (strcmp(satLine, satLogged) == 0) return;
  strcpy(satLogged, satLine);
  Serial.print(satLine);
  Serial.print("\r\n");
}

void serviceGps(unsigned long now) {
  while (Serial1.available() > 0) {
    char c = (char)Serial1.read();
    unsigned long goodBefore = nmea.good, badBefore = nmea.badChecksum;
    NmeaSentence t = nmeaFeed(nmea, c);
    if (nmeaEcho) echoNmea(c, goodBefore, badBefore);
    if (t != NMEA_NONE) onSentence(t, now);
  }
  nmeaSatTick(nmea, now);  // stamps new GSV groups / GSA, expires them after 5 s
  serviceSatLog(now);
  evaluateGps(now);
  if (gpsState == GPS_FIX && now - lastFixLogMs >= FIX_LOG_MS) {
    lastFixLogMs = now;
    Serial.printf("fix lat=%.6f lon=%.6f kmh=", gpsLat, gpsLon);
    if (isnan(gpsKmh)) Serial.print("--");
    else Serial.printf("%.1f", gpsKmh);
    Serial.print(" crs=");
    if (isnan(gpsCourse)) Serial.print("--");
    else Serial.printf("%.0f", gpsCourse);
    Serial.printf(" sats=%d\r\n", nmea.data.sats);
  }
}

// ===================================================================
//  Accelerometer
// ===================================================================
float readAxisMv(uint8_t pin) {
  uint32_t sum = 0;
  for (int i = 0; i < ACC_OVERSAMPLE; i++) sum += analogReadMilliVolts(pin);
  return (float)sum / ACC_OVERSAMPLE;
}

void setAccState(AccState next) {
  if (next == accState) return;
  if (next == ACC_FAULT_RAIL)
    Serial.printf("acc %s -> FAULT_RAIL axis=%c mv=%d\r\n", accName(accState), accelAxisName(accHealth.axis),
                  accHealth.mv);
  else if (next == ACC_FAULT_RANGE)
    Serial.printf("acc %s -> FAULT_RANGE mag=%.2f\r\n", accName(accState), accRange.mag);
  else
    Serial.printf("acc %s -> %s\r\n", accName(accState), accName(next));
  accState = next;
  if (accFaulted())
    for (EvtChannel &c : evt) evtReset(c);
}

void logEvent(const EvtResult &e) {
  bool uncal = (accState == ACC_UNCAL);
  const char *flags = uncal && e.nogps ? "uncal,nogps" : uncal ? "uncal" : e.nogps ? "nogps" : "none";
  Serial.printf("event %s g=%+.2f ms=%lu kmh=", evtName(e.type), e.peakG, e.durMs);
  if (isnan(e.kmh)) Serial.print("--");
  else Serial.printf("%.0f", e.kmh);
  Serial.printf(" flags=%s\r\n", flags);
  snprintf(lastEvent, sizeof lastEvent, "%s %+.2fg %s", evtName(e.type), e.peakG, flags);
  trip.events[e.type]++;
  tripDirty = true;
}

void finishCapture() {
  float mv[3];
  for (int i = 0; i < 3; i++) mv[i] = (float)(capSum[i] / capN);
  for (int i = 0; i < 3; i++) capMv[capPos][i] = mv[i];
  capHave[capPos] = true;
  Serial.printf("cal %s mv=%.0f,%.0f,%.0f\r\n", CAL_POS_NAMES[capPos], mv[0], mv[1], mv[2]);
  capPos = -1;
}

void finishLevel() {
  lvlCap = false;
  float m[3];
  for (int i = 0; i < 3; i++) {
    double mean = lvlSum[i] / lvlN;
    double var = lvlSq[i] / lvlN - mean * mean;
    if (var > (double)ACC_LEVEL_MAX_SD_G * ACC_LEVEL_MAX_SD_G) { Serial.println("cal level reject moving"); return; }
    m[i] = (float)mean;
  }
  float mag = accelMag(m);
  if (!(fabsf(mag - 1.0f) <= ACC_LEVEL_MAG_TOL_G)) { Serial.printf("cal level reject mag=%.2f\r\n", mag); return; }
  float p, r;
  accelLevelFromGravity(m, p, r);
  if (!(fabsf(p) <= ACC_LEVEL_MAX_DEG) || !(fabsf(r) <= ACC_LEVEL_MAX_DEG)) {
    Serial.println("cal level reject tilt");
    return;
  }
  if (prefs.begin("trip", false)) {
    prefs.putFloat("lvl_p", p);
    prefs.putFloat("lvl_r", r);
    prefs.end();
  }
  accelLevelSet(level, p, r);
  lpfSeeded = false;
  Serial.printf("cal level ok pitch=%+.1f roll=%+.1f\r\n", tidyDeg(p), tidyDeg(r));
}

void sampleAccel(unsigned long now, unsigned long dtMs) {
  for (int i = 0; i < 3; i++) accMv[i] = readAxisMv(ACC_PINS[i]);
  int bad = accelBadAxis(accMv, cal);

  if (capPos >= 0) {
    if (bad >= 0) {
      Serial.printf("cal %s reject fault\r\n", CAL_POS_NAMES[capPos]);
      capPos = -1;
    } else {
      for (int i = 0; i < 3; i++) capSum[i] += accMv[i];
      capN++;
      if (now - capStart >= ACC_CAL_CAPTURE_MS) finishCapture();
    }
  }

  float raw[3];  // sensor frame, tumble cal applied
  if (bad < 0)
    for (int i = 0; i < 3; i++) raw[i] = accelMvToG(accMv[i], cal, i);

  if (lvlCap) {
    if (bad >= 0) {
      Serial.println("cal level reject fault");
      lvlCap = false;
    } else {
      for (int i = 0; i < 3; i++) { lvlSum[i] += raw[i]; lvlSq[i] += (double)raw[i] * raw[i]; }
      lvlN++;
      if (now - lvlStart >= ACC_LEVEL_CAPTURE_MS) finishLevel();
    }
  }

  if (accelHealthUpdate(accHealth, bad, bad >= 0 ? accMv[bad] : NAN, now)) {
    accRange = AccelRange();  // start the range check fresh after any rail change
    if (accHealth.faulted) lpfSeeded = false;
    setAccState(accTargetState());
  }

  if (bad >= 0) {  // never filter or detect on an implausible sample
    for (float &g : accRawG) g = NAN;
    return;
  }
  accelLevelApply(level, raw);
  for (int i = 0; i < 3; i++) accRawG[i] = raw[i];
  for (int i = 0; i < 3; i++) accG[i] = lpfSeeded ? accelLpf(accG[i], raw[i], (float)dtMs, ACC_LPF_TAU_MS) : raw[i];
  lpfSeeded = true;

  if (!accHealth.faulted) {
    bool parkedOrUnknown = !(gpsState == GPS_FIX && !isnan(gpsKmh) && gpsKmh >= ACC_RANGE_PARKED_KMH);
    if (accelRangeUpdate(accRange, accelMag(accG), parkedOrUnknown, now)) setAccState(accTargetState());
  }
  if (accFaulted()) { peakHoldReset(peakHold); return; }

  if (calBusy() || (calCmdSeen && now - lastCalCmdMs < CAL_QUIET_MS)) {
    for (EvtChannel &c : evt) evtReset(c);  // the board is being handled, not driven
    peakHoldReset(peakHold);
    return;
  }

  bool zOk = fabsf(accG[AX_Z] - 1.0f) <= EVT_Z_TOL_G;
  if (tripPeakSample(trip, peakHold, accG[AX_X], accG[AX_Y], zOk, now)) tripDirty = true;

  bool gpsOk = (gpsState == GPS_FIX);
  for (uint8_t t = 0; t < EVT_TYPES; t++) {
    EvtResult r;
    if (evtStep(evt[t], t, accG[AX_X], accG[AX_Y], accG[AX_Z], now, gpsOk, gpsOk ? gpsKmh : NAN, r)) logEvent(r);
    if (evt[t].justDropped) {
      evt[t].justDropped = false;
      Serial.printf("event %s dropped ms>%d\r\n", evtName(t), EVT_MAX_MS);
    }
  }
}

// ===================================================================
//  Tumble / level calibration
// ===================================================================
void printCalGuide() {
  Serial.println("cal tumble: warm up 5 min, flat level table, keep still in each position");
  Serial.println("cal  1 component side up      -> cal z+");
  Serial.println("cal  2 upside down            -> cal z-");
  Serial.println("cal  3 X arrow pointing up    -> cal x+");
  Serial.println("cal  4 X arrow pointing down  -> cal x-");
  Serial.println("cal  5 Y arrow pointing up    -> cal y+");
  Serial.println("cal  6 Y arrow pointing down  -> cal y-");
  Serial.println("cal  then: cal save   (cal clear = back to nominal)");
  Serial.println("cal mount: in the car, parked on level ground, engine off -> cal level  (cal level clear)");
}

void startCapture(int pos, unsigned long now) {
  if (accFaulted()) { Serial.printf("cal %s reject fault\r\n", CAL_POS_NAMES[pos]); return; }
  if (calBusy()) { Serial.println("cal busy"); return; }
  capPos = pos;
  capStart = now;
  capN = 0;
  for (double &s : capSum) s = 0;
  Serial.printf("cal %s capturing 2 s, keep still\r\n", CAL_POS_NAMES[pos]);
}

void startLevel(unsigned long now) {
  if (accFaulted()) { Serial.println("cal level reject fault"); return; }
  if (calBusy()) { Serial.println("cal busy"); return; }
  lvlCap = true;
  lvlStart = now;
  lvlN = 0;
  for (int i = 0; i < 3; i++) lvlSum[i] = lvlSq[i] = 0;
  Serial.println("cal level capturing 5 s, keep still");
}

void levelClear() {
  accelLevelClear(level);
  if (prefs.begin("trip", false)) {
    prefs.remove("lvl_p");
    prefs.remove("lvl_r");
    prefs.end();
  }
  lpfSeeded = false;
  Serial.println("cal level cleared");
}

void calSave() {
  char missing[24] = "";
  for (int p = 0; p < CAL_POSITIONS; p++)
    if (!capHave[p]) { strcat(missing, " "); strcat(missing, CAL_POS_NAMES[p]); }
  if (missing[0]) { Serial.printf("cal tumble reject missing%s\r\n", missing); return; }

  AccelCal c;
  c.valid = true;
  for (int a = 0; a < 3; a++) {
    float up = capMv[2 * a][a], down = capMv[2 * a + 1][a];
    c.zeroMv[a] = (up + down) / 2;
    c.mvPerG[a] = (up - down) / 2;
    if (!(c.mvPerG[a] >= ACC_CAL_GAIN_MIN && c.mvPerG[a] <= ACC_CAL_GAIN_MAX)) {
      Serial.printf("cal tumble reject gain %c=%.0f\r\n", accelAxisName(a), c.mvPerG[a]);
      return;
    }
    float zmin = a == AX_Z ? ACC_CAL_ZERO_Z_MIN : ACC_CAL_ZERO_XY_MIN;
    float zmax = a == AX_Z ? ACC_CAL_ZERO_Z_MAX : ACC_CAL_ZERO_XY_MAX;
    if (!(c.zeroMv[a] >= zmin && c.zeroMv[a] <= zmax)) {
      Serial.printf("cal tumble reject zero %c=%.0f\r\n", accelAxisName(a), c.zeroMv[a]);
      return;
    }
  }
  for (int p = 0; p < CAL_POSITIONS; p++) {
    int own = p / 2;
    for (int b = 0; b < 3; b++) {
      if (b == own) continue;
      float g = (capMv[p][b] - c.zeroMv[b]) / c.mvPerG[b];
      if (fabsf(g) > ACC_CAL_CROSS_G) {
        Serial.printf("cal tumble reject cross %s %c=%+.2f\r\n", CAL_POS_NAMES[p], accelAxisName(b), g);
        return;
      }
    }
  }
  cal = c;
  saveCal();
  Serial.printf("cal tumble ok zx=%.0f gx=%.0f zy=%.0f gy=%.0f zz=%.0f gz=%.0f\r\n", c.zeroMv[0], c.mvPerG[0],
                c.zeroMv[1], c.mvPerG[1], c.zeroMv[2], c.mvPerG[2]);
  lpfSeeded = false;
  setAccState(accTargetState());
}

void calClear() {
  accelCalNominal(cal);
  clearCalNvs();
  for (bool &h : capHave) h = false;
  lpfSeeded = false;
  Serial.println("cal cleared");
  setAccState(accTargetState());
}

// ===================================================================
//  WiFi / web
// ===================================================================
void handleRoot() { server.send(200, "text/html", DASH_HTML); }

// Runs in the web task: reads only the snapshot (under the mutex) and its own jsonBuf.
void handleStatus() {
  WebShared w;
  if (!webMutex || xSemaphoreTake(webMutex, pdMS_TO_TICKS(WEB_LOCK_MS)) != pdTRUE) {
    server.send(503, "application/json", "{\"error\":\"busy\"}");
    return;
  }
  w = webShared;
  xSemaphoreGive(webMutex);
  w.lastEvent[sizeof w.lastEvent - 1] = 0;
  w.s.lastEvent = w.lastEvent;
  w.s.upS = millis() / 1000;
  int n = buildStatusJson(jsonBuf, sizeof jsonBuf, w.s);
  server.sendHeader("Cache-Control", "no-store");
  if (n < 0) server.send(500, "application/json", "{\"error\":\"json overflow\"}");
  else server.send(200, "application/json", jsonBuf);
}

// Runs in loop(): copies the current state for the web task.
void publishSnapshot() {
  WebShared w;
  memset(&w, 0, sizeof w);
  StatusSnapshot &s = w.s;
  s.gps = gpsName(gpsState);  // string literals: safe to share
  s.fix = (gpsState == GPS_FIX);
  s.sats = nmea.data.sats;
  s.hdop = nmea.data.hdop;
  s.lat = gpsLat;
  s.lon = gpsLon;
  bool showMotion = (gpsState == GPS_FIX || gpsState == GPS_STALE);
  s.kmh = showMotion ? gpsKmh : NAN;
  s.course = showMotion ? gpsCourse : NAN;
  s.altM = nmea.data.altM;
  s.utcHms = nmea.data.utcHms;
  s.acc = accName(accState);
  s.uncal = (accState == ACC_UNCAL) || !cal.valid;
  bool gOk = !accFaulted() && lpfSeeded;
  s.gx = gOk ? accG[AX_X] : NAN;
  s.gy = gOk ? accG[AX_Y] : NAN;
  s.gz = gOk ? accG[AX_Z] : NAN;
  s.distM = trip.distM;
  s.maxKmh = trip.maxKmh;
  s.movingS = trip.movingS;
  for (int i = 0; i < 4; i++) s.ev[i] = trip.events[i];
  s.maxGLon = trip.maxGLon;
  s.maxGLat = trip.maxGLat;
  s.lastEvent = nullptr;
  s.supplyV = supplyV;
  strncpy(w.lastEvent, lastEvent, sizeof w.lastEvent - 1);
  if (webMutex && xSemaphoreTake(webMutex, pdMS_TO_TICKS(5)) == pdTRUE) {
    webShared = w;
    xSemaphoreGive(webMutex);
  }
}

void webServiceOnce() { server.handleClient(); }

void webTask(void *) {
  for (;;) {
    webServiceOnce();
    vTaskDelay(pdMS_TO_TICKS(WEB_POLL_MS));
  }
}

void printApLine() {
  Serial.print("wifi ap " AP_SSID " ");
  Serial.print(WiFi.softAPIP());
  Serial.printf(" pass=%s\r\n", apPass);
}

// Stations connected to the AP (0 while it is down); logs each change.
void pollClients() {
  uint8_t n = wifiUp ? WiFi.softAPgetStationNum() : 0;
  if (n == wifiClients) return;
  wifiClients = n;
  Serial.printf("wifi clients %u\r\n", (unsigned)n);
}

// `wifi` command: the AP's current state on one line (password included, as at boot).
void printWifi() {
  pollClients();
  Serial.print("wifi ap " AP_SSID " ");
  if (wifiUp) Serial.print(WiFi.softAPIP());
  else Serial.print("ip=--");
  Serial.printf(" pass=%s clients=%u up=%d\r\n", apPass, (unsigned)wifiClients, wifiUp ? 1 : 0);
}

void startWifi(unsigned long now) {
  lastWifiTryMs = now;
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(AP_SSID, apPass)) {
    wifiUp = false;
    Serial.println("wifi ap failed, retry 60 s");
    return;
  }
  wifiUp = true;
  passShowing = true;
  passShownMs = now;
  printApLine();
  if (!serverStarted) {
    server.on("/", handleRoot);
    server.on("/api/status", handleStatus);
    server.begin();
    serverStarted = true;
  }
  if (!webTaskStarted) {  // created once; from here on only the web task touches `server`
    if (xTaskCreatePinnedToCore(webTask, "web", WEB_TASK_STACK, nullptr, WEB_TASK_PRIO, nullptr, WEB_TASK_CORE) ==
        pdPASS)
      webTaskStarted = true;
    else
      Serial.println("web task failed");
  }
}

void setApPass(const char *p, unsigned long now) {
  int bad = apPassCheck(p);
  if (bad == 1) { Serial.printf("wifi pass reject len=%u (8..63)\r\n", (unsigned)strlen(p)); return; }
  if (bad == 2) { Serial.println("wifi pass reject chars"); return; }
  if (prefs.begin("trip", false)) {
    prefs.putString("ap_pass", p);
    prefs.end();
  }
  strncpy(apPass, p, sizeof apPass - 1);
  apPass[sizeof apPass - 1] = 0;
  apPassCustom = true;
  Serial.println("wifi pass set");
  startWifi(now);  // re-applies the AP with the new passphrase (clients reconnect)
}

void clearApPass(unsigned long now) {
  if (prefs.begin("trip", false)) {
    prefs.remove("ap_pass");
    prefs.end();
  }
  defaultApPass(apPass, sizeof apPass);
  apPassCustom = false;
  Serial.println("wifi pass cleared");
  startWifi(now);
}

// ===================================================================
//  TFT: every draw goes through op*(), which draws on the panel and,
//  with the mirror on, prints the same op as one "tft ..." line.
// ===================================================================
char tftLine[TFT_LINE_MAX];

void tftEmit(int n) {
  if (tftMirror && n > 0 && n < (int)sizeof tftLine) Serial.write(tftLine);
}

void opFillScreen(uint16_t c) {
  tft.fillScreen(c);
  if (tftMirror) tftEmit(snprintf(tftLine, sizeof tftLine, "tft F %04x\r\n", c));
}

void opFillRect(int x, int y, int w, int h, uint16_t c) {
  tft.fillRect(x, y, w, h, c);
  if (tftMirror) tftEmit(snprintf(tftLine, sizeof tftLine, "tft R %d %d %d %d %04x\r\n", x, y, w, h, c));
}

void opRect(int x, int y, int w, int h, uint16_t c) {
  tft.drawRect(x, y, w, h, c);
  if (tftMirror) tftEmit(snprintf(tftLine, sizeof tftLine, "tft r %d %d %d %d %04x\r\n", x, y, w, h, c));
}

void opLine(int x0, int y0, int x1, int y1, uint16_t c) {
  tft.drawLine(x0, y0, x1, y1, c);
  if (tftMirror) tftEmit(snprintf(tftLine, sizeof tftLine, "tft L %d %d %d %d %04x\r\n", x0, y0, x1, y1, c));
}

void opCircle(int x, int y, int r, uint16_t c) {
  tft.drawCircle(x, y, r, c);
  if (tftMirror) tftEmit(snprintf(tftLine, sizeof tftLine, "tft C %d %d %d %04x\r\n", x, y, r, c));
}

void opFillCircle(int x, int y, int r, uint16_t c) {
  tft.fillCircle(x, y, r, c);
  if (tftMirror) tftEmit(snprintf(tftLine, sizeof tftLine, "tft c %d %d %d %04x\r\n", x, y, r, c));
}

// bg < 0 = transparent (only the glyph pixels are drawn).
void opText(int x, int y, int sx, int sy, uint16_t fg, int32_t bg, const char *s) {
  char t[TFT_TEXT_MAX + 1];
  strncpy(t, s, TFT_TEXT_MAX);
  t[TFT_TEXT_MAX] = 0;
  for (char *p = t; *p; p++)
    if (*p < 0x20 || *p > 0x7e) *p = '?';  // one line per op, plain ASCII
  tft.setTextSize(sx, sy);
  if (bg < 0) tft.setTextColor(fg);
  else tft.setTextColor(fg, (uint16_t)bg);
  tft.setCursor(x, y);
  tft.print(t);
  if (!tftMirror) return;
  if (bg < 0) tftEmit(snprintf(tftLine, sizeof tftLine, "tft T %d %d %d %d %04x - %s\r\n", x, y, sx, sy, fg, t));
  else tftEmit(snprintf(tftLine, sizeof tftLine, "tft T %d %d %d %d %04x %04x %s\r\n", x, y, sx, sy, fg, (uint16_t)bg, t));
}

// Design grid is 480x320; scaled to the panel (1:1 on the ILI9488, 2/3 on Wokwi's ILI9341).
int X(int v) { return (int)((int32_t)v * tft.width() / 480); }
int Y(int v) { return (int)((int32_t)v * tft.height() / 320); }
int textSx(int n) { return max(1, (int)lround(n * tft.width() / 480.0)); }
int textSy(int n) { return max(1, (int)lround(n * tft.height() / 320.0)); }
void text(int x, int y, int size, uint16_t fg, const char *s) {
  opText(X(x), Y(y), textSx(size), textSy(size), fg, -1, s);
}

// ---- widgets: redrawn only when text or colour changed ----
enum TftSlot {
  W_SPEED, W_BADGE, W_SATS, W_HDG, W_LAT, W_LON, W_GLON, W_GLAT, W_ACC, W_DIST, W_MAX, W_EVENTS, W_LAST,
  W_WIFI, W_TEMP, W_PW, W_SATSUM, W_SLOTS
};
struct TftShown {
  char s[TFT_TEXT_MAX + 1];
  uint16_t fg, bg;
  bool valid;
};
TftShown tftShown[W_SLOTS];

#define BALL_CX 72
#define BALL_CY 204
#define BALL_R  56   // ring = 1 g
#define BALL_DOT 6
bool ballDrawn = false;
int ballDotX = -1, ballDotY = -1;  // panel px of the dot on screen; -1 = no dot
uint16_t ballDotC = 0;

// Box x,y,w,h in design units; text at (x+inset, y+inset), cut to the box width.
void widget(int slot, int x, int y, int w, int h, int inset, int size, uint16_t fg, uint16_t bg, const char *s) {
  char t[TFT_TEXT_MAX + 1];
  size_t maxChars = (size_t)((w - inset) / (6 * size));
  if (maxChars > TFT_TEXT_MAX) maxChars = TFT_TEXT_MAX;
  strncpy(t, s, maxChars);
  t[maxChars] = 0;
  TftShown &k = tftShown[slot];
  if (k.valid && k.fg == fg && k.bg == bg && strcmp(k.s, t) == 0) return;
  strcpy(k.s, t);
  k.fg = fg;
  k.bg = bg;
  k.valid = true;
  opFillRect(X(x), Y(y), X(x + w) - X(x), Y(y + h) - Y(y), bg);
  text(x + inset, y + inset, size, fg, t);
}

const char *compass8(float deg) {
  static const char *const N[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int i = (int)lroundf(deg / 45.0f) % 8;
  return N[i < 0 ? i + 8 : i];
}

void drawBall(bool gOk) {
  int cx = X(BALL_CX), cy = Y(BALL_CY), r = X(BALL_R), dr = max(2, X(BALL_DOT));
  int dx = -1, dy = -1;
  uint16_t dc = accState == ACC_UNCAL ? C_YELLOW : C_CYAN;
  if (gOk) {
    float lon = accG[AX_X], lat = accG[AX_Y];
    float m = sqrtf(lon * lon + lat * lat);
    if (m > 1.0f) { lon /= m; lat /= m; }  // clamp to the ring
    dx = cx - (int)lroundf(lat * r);       // +lat = left
    dy = cy - (int)lroundf(lon * r);       // +lon = forward = up
  }
  if (ballDrawn && dx == ballDotX && dy == ballDotY && (dx < 0 || dc == ballDotC)) return;
  if (ballDrawn && ballDotX >= 0) opFillCircle(ballDotX, ballDotY, dr, C_BG);  // erase the old dot
  opCircle(cx, cy, r, C_LINE);
  opLine(cx - r, cy, cx + r, cy, C_LINE);
  opLine(cx, cy - r, cx, cy + r, C_LINE);
  if (dx >= 0) opFillCircle(dx, dy, dr, dc);
  ballDrawn = true;
  ballDotX = dx;
  ballDotY = dy;
  ballDotC = dc;
}

// ---- satellite signal bars ----
// One bar per satellite (max SAT_BARS, sorted by PRN), height = SNR 0..50 dB.
// NO_FIX: big view in the speed area with a summary line. Otherwise: compact
// strip under the speed. Each slot remembers what it shows; only changed bars /
// labels are redrawn, at most once per SAT_DRAW_MS (mode switch / sync at once).
#define SAT_BARS     12
#define SAT_X0       8      // slot i spans SAT_X0 + i*SAT_SLOT_W .. +SAT_SLOT_W (12 x 19 = 228)
#define SAT_SLOT_W   19
#define SAT_BAR_DX   3      // bar inset in its slot
#define SAT_BAR_W    13
#define SAT_STUB_H   3      // in view, not heard (or < 2 dB)
#define SAT_DRAW_MS  1000UL
#define SAT_BIG_X    8      // whole top-left box (speed, km/h, big bars): 8,8,228,120
#define SAT_BIG_Y    8
#define SAT_BIG_W    228
#define SAT_BIG_H    120
const SatGeom SAT_GEOM_BIG = {28, 100, 116, 80, 119};   // summary 8,8,228,18 above it
const SatGeom SAT_GEOM_SMALL = {84, 44, 117, 30, 120};  // under the speed digits (end y=80)
SatMode satMode = SATM_NONE;
SatSlot satSlot[SAT_BARS];
bool satLineShown = false;  // the 30 dB line is drawn only while there is a bar

// The SAT_BARS satellites to show: best first (used, then SNR, then PRN), then sorted by PRN.
uint8_t satPick(const SatSummary &s, SatRow *out) {
  SatRow r[NMEA_SAT_MAX];
  uint8_t n = s.n;
  memcpy(r, s.row, n * sizeof r[0]);
  auto better = [](const SatRow &a, const SatRow &b) {
    if (a.used != b.used) return a.used;
    if (a.snr != b.snr) return a.snr > b.snr;
    return a.prn < b.prn;
  };
  for (uint8_t i = 1; i < n; i++)
    for (uint8_t j = i; j > 0 && better(r[j], r[j - 1]); j--) { SatRow x = r[j]; r[j] = r[j - 1]; r[j - 1] = x; }
  if (n > SAT_BARS) n = SAT_BARS;
  for (uint8_t i = 1; i < n; i++)
    for (uint8_t j = i; j > 0 && r[j].prn < r[j - 1].prn; j--) { SatRow x = r[j]; r[j] = r[j - 1]; r[j - 1] = x; }
  memcpy(out, r, n * sizeof r[0]);
  return n;
}

int satBarH(const SatRow &r, const SatGeom &g) {
  int db = r.snr > SAT_DB_MAX ? SAT_DB_MAX : r.snr;
  int h = (db * g.h + SAT_DB_MAX / 2) / SAT_DB_MAX;
  return h < SAT_STUB_H ? SAT_STUB_H : h;
}

uint16_t satBarC(const SatRow &r) {
  if (r.used) return C_GREEN;
  if (r.snr <= 0) return C_STUB;
  return r.snr >= SAT_STRONG_DB ? C_BLUE : C_ORANGE;
}

void satLine30(const SatGeom &g, int x0, int x1) {  // design x0..x1 (exclusive)
  int y = Y(g.base - SAT_STRONG_DB * g.h / SAT_DB_MAX);
  opLine(X(x0), y, X(x1) - 1, y, C_LINE);
}

// Draws slot i (prn 0 = empty). `clear`: the slot still shows something old.
void satDrawSlot(int i, const SatGeom &g, uint8_t prn, int h, uint16_t c, bool clear) {
  SatSlot &k = satSlot[i];
  int sx = SAT_X0 + i * SAT_SLOT_W;
  if (!clear || k.h != h || k.c != c || k.prn != prn) {
    if (clear) {  // bar column only (the label row below it is separate)
      int top = g.base - g.h;
      opFillRect(X(sx), Y(top), X(sx + SAT_SLOT_W) - X(sx), Y(g.base) - Y(top), C_BG);
      if (satLineShown) satLine30(g, sx, sx + SAT_SLOT_W);
    }
    if (prn) {
      int bx = X(sx + SAT_BAR_DX);
      opFillRect(bx, Y(g.base - h), X(sx + SAT_BAR_DX + SAT_BAR_W) - bx, Y(g.base) - Y(g.base - h), c);
    }
  }
  if (!clear || k.prn != prn) {
    if (clear) opFillRect(X(sx), Y(g.lblY), X(sx + SAT_SLOT_W) - X(sx), Y(g.lblY + 8) - Y(g.lblY), C_BG);
    if (prn) {
      char l[4];
      int n = snprintf(l, sizeof l, "%u", prn);
      text(sx + (SAT_SLOT_W - 6 * n + 1) / 2, g.lblY, 1, C_DIM, l);
    }
  }
  k.prn = prn;
  k.h = h;
  k.c = c;
  k.valid = true;
}

// Returns the mode in use (the caller skips the speed widget in SATM_BIG).
SatMode drawSats(unsigned long now) {
  SatMode want = gpsState == GPS_NO_FIX ? SATM_BIG : SATM_SMALL;
  bool switched = (want != satMode);
  if (!switched && now - lastSatDrawMs < SAT_DRAW_MS) return satMode;
  lastSatDrawMs = now;
  if (switched) {
    if (satMode != SATM_NONE) opFillRect(X(SAT_BIG_X), Y(SAT_BIG_Y), X(SAT_BIG_X + SAT_BIG_W) - X(SAT_BIG_X),
                                         Y(SAT_BIG_Y + SAT_BIG_H) - Y(SAT_BIG_Y), C_BG);
    if (want == SATM_SMALL) {
      text(168, 64, 2, C_DIM, "km/h");
      tftShown[W_SPEED].valid = false;
    }
    tftShown[W_SATSUM].valid = false;
    for (SatSlot &k : satSlot) k.valid = false;
    satLineShown = false;
    satMode = want;
  }
  const SatGeom &g = want == SATM_BIG ? SAT_GEOM_BIG : SAT_GEOM_SMALL;
  SatSummary s;
  satSummary(s);
  if (want == SATM_BIG) {
    char t[TFT_TEXT_MAX + 1];
    if (!s.valid) widget(W_SATSUM, 8, 8, 228, 18, 0, 2, C_DIM, C_BG, "SAT -- no GSV data");
    else {
      if (s.best > 0) snprintf(t, sizeof t, "SAT %u/%u best %ddB", s.heard, s.view, s.best);
      else snprintf(t, sizeof t, "SAT %u/%u best --", s.heard, s.view);
      widget(W_SATSUM, 8, 8, 228, 18, 0, 2, C_FG, C_BG, t);
    }
  }
  SatRow r[SAT_BARS];
  uint8_t n = satPick(s, r);
  bool fresh = !satSlot[0].valid;
  if (!fresh && (n > 0) != satLineShown) {  // first bar / last bar gone: start the bar area over
    opFillRect(X(SAT_X0), Y(g.areaY), X(SAT_X0 + SAT_BARS * SAT_SLOT_W) - X(SAT_X0), Y(g.areaY + g.areaH) - Y(g.areaY), C_BG);
    for (SatSlot &k : satSlot) k.valid = false;
    fresh = true;
  }
  if (fresh) {
    satLineShown = n > 0;
    if (satLineShown) satLine30(g, SAT_X0, SAT_X0 + SAT_BARS * SAT_SLOT_W);
  }
  for (int i = 0; i < SAT_BARS; i++) {
    if (i < n) satDrawSlot(i, g, r[i].prn, satBarH(r[i], g), satBarC(r[i]), !fresh);
    else if (fresh) satDrawSlot(i, g, 0, 0, 0, false);
    else satDrawSlot(i, g, 0, 0, 0, true);
  }
  return satMode;
}

void tftUpdate(unsigned long now) {
  char t[TFT_TEXT_MAX + 1];
  const NmeaData &d = nmea.data;

  // speed (or, while NO_FIX, the satellite bars in its place)
  if (drawSats(now) != SATM_BIG) {
    if (gpsState == GPS_FIX && !isnan(gpsKmh)) { snprintf(t, sizeof t, "%3.0f", gpsKmh); widget(W_SPEED, 8, 16, 156, 64, 0, 8, C_FG, C_BG, t); }
    else if (gpsState == GPS_STALE && !isnan(gpsKmh)) { snprintf(t, sizeof t, "%3.0f", gpsKmh); widget(W_SPEED, 8, 16, 156, 64, 0, 8, C_ORANGE, C_BG, t); }
    else widget(W_SPEED, 8, 16, 156, 64, 0, 8, C_DIM, C_BG, " --");
  }

  // GPS badge
  uint16_t bc = gpsState == GPS_FIX ? C_GREEN : gpsState == GPS_NO_FIX ? C_YELLOW : gpsState == GPS_STALE ? C_ORANGE : C_RED;
  widget(W_BADGE, 240, 8, 120, 28, 6, 2, gpsState == GPS_NO_DATA ? C_FG : C_BG, bc, gpsName(gpsState));

  if (isnan(d.hdop)) snprintf(t, sizeof t, "SAT %d HDOP --", d.sats);
  else snprintf(t, sizeof t, "SAT %d HDOP %.1f", d.sats, d.hdop);
  widget(W_SATS, 240, 44, 232, 18, 0, 2, C_FG, C_BG, t);

  bool showMotion = (gpsState == GPS_FIX || gpsState == GPS_STALE);
  uint16_t posC = gpsState == GPS_FIX ? C_FG : C_DIM;
  if (showMotion && !isnan(gpsCourse)) {
    int c = (int)lroundf(gpsCourse) % 360;  // 359.6 -> "000 N", never "360"
    snprintf(t, sizeof t, "HDG %03d %s", c, compass8((float)c));
  }
  else snprintf(t, sizeof t, "HDG --");
  widget(W_HDG, 240, 66, 232, 18, 0, 2, posC, C_BG, t);
  if (isnan(gpsLat)) snprintf(t, sizeof t, "LAT --");
  else snprintf(t, sizeof t, "LAT %+.6f", gpsLat);
  widget(W_LAT, 240, 88, 232, 18, 0, 2, posC, C_BG, t);
  if (isnan(gpsLon)) snprintf(t, sizeof t, "LON --");
  else snprintf(t, sizeof t, "LON %+.6f", gpsLon);
  widget(W_LON, 240, 110, 232, 18, 0, 2, posC, C_BG, t);

  // accelerometer
  bool gOk = !accFaulted() && lpfSeeded;
  drawBall(gOk);
  if (gOk) snprintf(t, sizeof t, "G LON %+.2f", fabsf(accG[AX_X]) < 0.005f ? 0.0f : accG[AX_X]);  // never -0.00
  else snprintf(t, sizeof t, "G LON --");
  widget(W_GLON, 150, 146, 186, 18, 0, 2, C_FG, C_BG, t);
  if (gOk) snprintf(t, sizeof t, "G LAT %+.2f", fabsf(accG[AX_Y]) < 0.005f ? 0.0f : accG[AX_Y]);
  else snprintf(t, sizeof t, "G LAT --");
  widget(W_GLAT, 150, 170, 186, 18, 0, 2, C_FG, C_BG, t);
  snprintf(t, sizeof t, "ACC %s", accName(accState));
  widget(W_ACC, 150, 194, 186, 18, 0, 2, accFaulted() ? C_RED : accState == ACC_UNCAL ? C_YELLOW : C_GREEN, C_BG, t);

  // trip
  snprintf(t, sizeof t, "%.1f km", trip.distM / 1000.0);
  widget(W_DIST, 342, 146, 138, 18, 0, 2, C_FG, C_BG, t);
  snprintf(t, sizeof t, "MAX %.0fkm/h", trip.maxKmh);
  widget(W_MAX, 342, 170, 138, 18, 0, 2, C_FG, C_BG, t);
  snprintf(t, sizeof t, "EVENTS B%lu A%lu L%lu R%lu", (unsigned long)trip.events[0], (unsigned long)trip.events[1],
           (unsigned long)trip.events[2], (unsigned long)trip.events[3]);
  widget(W_EVENTS, 150, 222, 330, 18, 0, 2, C_FG, C_BG, t);
  // counts restored from the checkpoint but no event yet this boot: the text was not persisted
  const char *le = lastEvent[0] ? lastEvent : tripEventTotal(trip) ? "last event before reboot" : "no events yet";
  widget(W_LAST, 150, 246, 330, 18, 0, 2, lastEvent[0] ? C_YELLOW : C_DIM, C_BG, le);

  // status bar
  if (wifiUp) snprintf(t, sizeof t, "WiFi " AP_SSID " %s", WiFi.softAPIP().toString().c_str());
  else snprintf(t, sizeof t, "WiFi down, retry 60 s");
  widget(W_WIFI, 8, 276, 384, 18, 0, 2, wifiUp ? C_FG : C_RED, C_BAR, t);
  if (isnan(chipTempC)) snprintf(t, sizeof t, "--C");
  else snprintf(t, sizeof t, "%.1fC", chipTempC);
  widget(W_TEMP, 396, 276, 80, 18, 0, 2, C_FG, C_BAR, t);
  if (passShowing && wifiUp && now - passShownMs < TFT_PASS_MS) snprintf(t, sizeof t, "PW %s", apPass);
  else {
    passShowing = false;
    snprintf(t, sizeof t, "clients=%u", (unsigned)wifiClients);
  }
  widget(W_PW, 8, 298, 464, 18, 0, 2, C_FG, C_BAR, t);
}

// Static parts + every widget (boot and `tft sync`).
void tftDrawAll(unsigned long now) {
  for (TftShown &k : tftShown) k.valid = false;
  ballDrawn = false;
  ballDotX = ballDotY = -1;
  satMode = SATM_NONE;  // drawSats() redraws km/h or the big bars, and every bar
  opFillScreen(C_BG);
  opLine(0, Y(134), tft.width() - 1, Y(134), C_LINE);
  opFillRect(0, Y(270), tft.width(), tft.height() - Y(270), C_BAR);
  tftUpdate(now);
}

void tftBegin() {
  SPI.begin(TFT_SCK, -1, TFT_MOSI, -1);  // no MISO: keeps GPIO13 (default FSPI MISO) free for the backlight
  tft.begin();                           // its SPI.begin() is then a no-op
  tft.setRotation(1);                    // landscape 480x320
  tft.setTextWrap(false);
  tft.initBacklight(TFT_BL);
  tft.setBacklight(255);
}

// ===================================================================
//  Serial commands
// ===================================================================
void printMv(const char *key, float mv) {
  if (isnan(mv)) Serial.printf(" %s=--", key);
  else Serial.printf(" %s=%.0f", key, mv);
}

void printStatus() {
  Serial.printf("status gps=%s sats=%d hdop=", gpsName(gpsState), nmea.data.sats);
  printHdop(nmea.data.hdop);
  Serial.print(" kmh=");
  if (gpsState == GPS_FIX && !isnan(gpsKmh)) Serial.printf("%.1f", gpsKmh);
  else Serial.print("--");
  Serial.printf(" acc=%s", accName(accState));
  if (accFaulted() || !lpfSeeded) Serial.print(" x=-- y=-- z=--");
  else Serial.printf(" x=%+.2f y=%+.2f z=%+.2f", accG[0], accG[1], accG[2]);
  Serial.printf(" dist_m=%.0f max_kmh=%.1f brake=%lu accel=%lu corner_l=%lu corner_r=%lu", trip.distM, trip.maxKmh,
                (unsigned long)trip.events[0], (unsigned long)trip.events[1], (unsigned long)trip.events[2],
                (unsigned long)trip.events[3]);
  Serial.printf(" nmea_ok=%lu nmea_bad=%lu nmea_malformed=%lu wifi=%d tft=1", nmea.good, nmea.badChecksum,
                nmea.malformed, wifiUp ? 1 : 0);
  printMv("mvx", accMv[0]);
  printMv("mvy", accMv[1]);
  printMv("mvz", accMv[2]);
  if (level.valid) Serial.printf(" pitch=%+.1f roll=%+.1f", tidyDeg(level.pitchDeg), tidyDeg(level.rollDeg));
  else Serial.print(" pitch=-- roll=--");
  Serial.printf(" clients=%u\r\n", (unsigned)wifiClients);
}

// One "raw ..." line, built in a buffer and written with a single call.
void rawNum(char *b, size_t cap, size_t &n, const char *key, double v, int decimals, bool plus) {
  if (n >= cap) return;
  int k;
  if (isnan(v)) k = snprintf(b + n, cap - n, " %s=--", key);
  else k = snprintf(b + n, cap - n, plus ? " %s=%+.*f" : " %s=%.*f", key, decimals, v);
  if (k > 0) n += (size_t)k;
}

void printRaw(unsigned long now) {
  char b[RAW_LINE_MAX];
  size_t n = (size_t)snprintf(b, sizeof b, "raw t=%lu", now);
  bool gOk = !accFaulted() && lpfSeeded;
  rawNum(b, sizeof b, n, "mvx", accMv[0], 0, false);
  rawNum(b, sizeof b, n, "mvy", accMv[1], 0, false);
  rawNum(b, sizeof b, n, "mvz", accMv[2], 0, false);
  rawNum(b, sizeof b, n, "gx", accRawG[0], 3, true);
  rawNum(b, sizeof b, n, "gy", accRawG[1], 3, true);
  rawNum(b, sizeof b, n, "gz", accRawG[2], 3, true);
  rawNum(b, sizeof b, n, "lon", gOk ? accG[AX_X] : NAN, 3, true);
  rawNum(b, sizeof b, n, "lat", gOk ? accG[AX_Y] : NAN, 3, true);
  const NmeaData &d = nmea.data;
  if (n < sizeof b) {
    int k = snprintf(b + n, sizeof b - n, " gps=%s sats=%d", gpsName(gpsState), d.sats);
    if (k > 0) n += (size_t)k;
  }
  rawNum(b, sizeof b, n, "hdop", d.hdop, 1, false);
  rawNum(b, sizeof b, n, "lat_deg", d.posValid ? d.lat : NAN, 6, false);
  rawNum(b, sizeof b, n, "lon_deg", d.posValid ? d.lon : NAN, 6, false);
  rawNum(b, sizeof b, n, "kmh", d.kmh, 1, false);
  rawNum(b, sizeof b, n, "crs", d.courseDeg, 0, false);
  rawNum(b, sizeof b, n, "alt", d.altM, 0, false);
  if (n < sizeof b) {
    int k = d.utcHms >= 0 ? snprintf(b + n, sizeof b - n, " utc=%06ld", d.utcHms)
                          : snprintf(b + n, sizeof b - n, " utc=--");
    if (k > 0) n += (size_t)k;
  }
  if (n < sizeof b) {
    SatSummary ss;
    satSummary(ss);
    int k = snprintf(b + n, sizeof b - n, " wifi=%d cli=%u view=%u heard=%u\r\n", wifiUp ? 1 : 0,
                     (unsigned)wifiClients, ss.view, ss.heard);
    if (k > 0) n += (size_t)k;
  }
  if (n >= sizeof b) { n = sizeof b - 3; b[n++] = '\r'; b[n++] = '\n'; b[n] = 0; }  // never in practice (<= ~260 B)
  Serial.write(b);
}

void rawCommand(const char *arg) {
  if (strcmp(arg, "off") == 0) { rawOn = false; saveConsole(); Serial.println("raw off"); return; }
  if (strcmp(arg, "on") != 0) {
    char *end = nullptr;
    long hz = strtol(arg, &end, 10);
    if (end == arg || *end || hz < 1 || hz > RAW_HZ_MAX) {
      Serial.printf("raw reject hz=%s (1..%d)\r\n", arg, RAW_HZ_MAX);
      return;
    }
    rawHz = (uint8_t)hz;
  }
  rawOn = true;
  saveConsole();
  Serial.printf("raw on hz=%u\r\n", rawHz);
}

void runCommand(const char *cmd, unsigned long now) {
  if (strncmp(cmd, "cal", 3) == 0 && (cmd[3] == 0 || cmd[3] == ' ')) {
    calCmdSeen = true;  // any cal command: the board is being handled
    lastCalCmdMs = now;
  }
  if (strcmp(cmd, "status") == 0) { printStatus(); return; }
  if (strcmp(cmd, "cal") == 0) { printCalGuide(); return; }
  if (strcmp(cmd, "cal save") == 0) { calSave(); return; }
  if (strcmp(cmd, "cal clear") == 0) { calClear(); return; }
  if (strcmp(cmd, "cal level") == 0) { startLevel(now); return; }
  if (strcmp(cmd, "cal level clear") == 0) { levelClear(); return; }
  if (strcmp(cmd, "trip reset") == 0) { resetTrip(); return; }
  if (strcmp(cmd, "wifi") == 0) { printWifi(); return; }
  if (strcmp(cmd, "wifi pass clear") == 0) { clearApPass(now); return; }
  if (strncmp(cmd, "raw ", 4) == 0) { rawCommand(cmd + 4); return; }
  if (strcmp(cmd, "nmea on") == 0 || strcmp(cmd, "nmea off") == 0) {
    nmeaEcho = (cmd[6] == 'n');
    echoIn = false;
    saveConsole();
    Serial.println(nmeaEcho ? "nmea echo on" : "nmea echo off");
    return;
  }
  if (strcmp(cmd, "tft mirror on") == 0 || strcmp(cmd, "tft mirror off") == 0) {
    tftMirror = (cmd[12] == 'n');
    saveConsole();
    Serial.println(tftMirror ? "tft mirror on" : "tft mirror off");
    return;
  }
  if (strcmp(cmd, "tft sync") == 0) { tftDrawAll(now); Serial.println("tft sync"); return; }
  if (strncmp(cmd, "wifi pass ", 10) == 0) { setApPass(cmd + 10, now); return; }
  if (strncmp(cmd, "cal ", 4) == 0) {
    for (int p = 0; p < CAL_POSITIONS; p++)
      if (strcmp(cmd + 4, CAL_POS_NAMES[p]) == 0) { startCapture(p, now); return; }
  }
  Serial.printf("unknown command: %s\r\n", cmd);
}

void serviceSerial(unsigned long now) {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n') {
      cmdBuf[cmdLen] = 0;
      while (cmdLen > 0 && cmdBuf[cmdLen - 1] == ' ') cmdBuf[--cmdLen] = 0;
      if (cmdOverflow) Serial.printf("command too long (max %d)\r\n", CMD_MAX);
      else if (cmdLen > 0) {
        runCommand(cmdBuf, now);
        publishSnapshot();  // the dashboard sees the result at once
      }
      cmdLen = 0;
      cmdOverflow = false;
    } else if (cmdLen < CMD_MAX) {
      cmdBuf[cmdLen++] = c;
    } else {
      cmdOverflow = true;  // never run a truncated command (e.g. a cut-off password)
    }
  }
}

// ===================================================================
//  Supply sense (optional)
// ===================================================================
void sampleSupply(unsigned long now) {
  float v = analogReadMilliVolts(VSENSE_PIN) * VSENSE_RATIO / 1000.0f + VSENSE_DIODE_V;
  if (v < VSENSE_MIN_V || v > VSENSE_MAX_V) v = NAN;
  supplyV = v;
  if (!isnan(v) && (isnan(supplyLogged) || fabsf(v - supplyLogged) > VSENSE_LOG_STEP)) {
    supplyLogged = v;
    Serial.printf("supply %.1f\r\n", v);
  }
  if (!isnan(v) && v > VSENSE_HIGH_V) supplyHighV = v;
  bool sag = !isnan(supplyHighV) && (isnan(v) || v < VSENSE_SAG_V);
  if (sag && !supplySagging) { supplySagging = true; supplySagSince = now; }
  if (!sag) supplySagging = false;
  if (supplySagging && now - supplySagSince >= VSENSE_SAG_MS) {
    supplyHighV = NAN;  // one emergency checkpoint per sag
    supplySagging = false;
    checkpointTrip(now);
  }
}

// ===================================================================
//  Setup / loop
// ===================================================================
void setup() {
  Serial.setTxBufferSize(SERIAL_TX_BUF);  // before begin(): raw lines queue, loop() does not wait on the UART
  Serial.begin(115200);
  pinMode(STATUS_LED, OUTPUT);
  digitalWrite(STATUS_LED, LOW);

  Serial1.setRxBufferSize(GPS_RX_BUF);  // before begin()
  Serial1.setTxBufferSize(GPS_TX_BUF);
  Serial1.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

  analogSetAttenuation(ADC_11db);

  tftBegin();

  if (!webMutex) webMutex = xSemaphoreCreateMutex();

  unsigned long now = millis();
  wifiClients = 0;
  loadApPass();
  startWifi(now);

  loadConsole();
  loadCal();
  loadLevel();
  accState = accHealthyState();
  loadTrip();
  chipTempC = temperatureRead();
  Serial.printf("chip temp=%.1fC\r\n", chipTempC);

  now = millis();
  lastAccMs = lastTftMs = lastBeatMs = lastLedMs = lastCheckpointMs = lastTempMs = lastSupplyMs = lastPublishMs = lastRawMs = lastClientsMs = now;
  lastFixLogMs = now - FIX_LOG_MS;
  lastSatLogMs = lastSatDrawMs = now;
  satLineBuild(satLogged, sizeof satLogged);  // nothing printed until the table / GSA says something
  Serial.printf("trip_tracker boot ok reset=%s\r\n", resetName(esp_reset_reason()));
  tftDrawAll(now);  // after loadConsole(): the mirror setting is known
  publishSnapshot();
  enableLoopWDT();  // loop() must come round within 5 s (task WDT); web runs in its own task
}

void loop() {
  unsigned long now = millis();

  serviceGps(now);
  serviceSerial(now);

  if (now - lastAccMs >= ACC_SAMPLE_MS) {
    unsigned long dt = now - lastAccMs;
    lastAccMs = now;
    sampleAccel(now, dt);
  }

  if (VSENSE_ENABLED && now - lastSupplyMs >= VSENSE_MS) {
    lastSupplyMs = now;
    sampleSupply(now);
  }

  if (!wifiUp && now - lastWifiTryMs >= WIFI_RETRY_MS) startWifi(now);

  if (now - lastClientsMs >= WIFI_CLIENTS_MS) {
    lastClientsMs = now;
    pollClients();
  }

  if (now - lastTftMs >= TFT_MS) {
    lastTftMs = now;
    tftUpdate(now);
  }

  if (now - lastCheckpointMs >= CHECKPOINT_MS) {
    lastCheckpointMs = now;
    if (tripDirty) checkpointTrip(now);
  }

  if (now - lastTempMs >= TEMP_LOG_MS) {
    lastTempMs = now;
    chipTempC = temperatureRead();
    Serial.printf("chip temp=%.1fC\r\n", chipTempC);
  }

  bool fast = (gpsState == GPS_NO_DATA) || accFaulted();
  if (now - lastLedMs >= (fast ? LED_FAST_MS : LED_SLOW_MS)) {
    lastLedMs = now;
    ledOn = !ledOn;
    digitalWrite(STATUS_LED, ledOn ? HIGH : LOW);
  }

  if (now - lastPublishMs >= WEB_SNAPSHOT_MS) {
    lastPublishMs = now;
    publishSnapshot();
  }

  if (rawOn && now - lastRawMs >= 1000UL / rawHz) {
    lastRawMs = now;
    printRaw(now);
  }

  if (now - lastBeatMs >= HEARTBEAT_MS) {
    lastBeatMs = now;
    Serial.printf("heartbeat %lu\r\n", now / 1000);
  }
}
