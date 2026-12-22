// Santa Tracker by Rodrigo Tech
// SPDX-FileCopyrightText: 2026 Rodrigo Tech
// SPDX-License-Identifier: MIT

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <SDRAM.h>
#include <mbed_rtc_time.h>
#include "PeripheralPins.h"
#include "pinmap.h"
#include "stm32h7xx_hal.h"
#include "src/map.h"
#include "src/route.h"
#include "src/drawings.h"
#include "src/fonts.h"

#define UTC_OFFSET_HOURS  0
#define FAST_TRIP_SECONDS 240

#define BRIGHTNESS      255
#define CONNECTOR_RIGHT 0
#define SPI_HZ          15000000UL
#define SCREEN_BGR      1
#define SCREEN_INVERT   0

#define PIN_LCD_CS    10
#define PIN_LCD_DC    6
#define PIN_LCD_RST   7
#define PIN_LCD_BL    5
#define PIN_TOUCH_RST 4

#define TOUCH_ADDR   0x38
#define TAP_MAX_MS   700
#define TAP_MAX_MOVE 16

#define SCR_W 480
#define SCR_H 320
#define MAP_BOTTOM 247
#define HOME_X 380.0f
#define HOME_Y 54.0f
#define CHIMNEY_X 332
#define CHIMNEY_Y 214
#define MAP_OPEN_MS 480
#define SLEIGH_ENTER_MS 800
#define SANTA_Y 6

struct RGB { float r, g, b; };
struct Rect { int x0, y0, x1, y1; };
struct Sprite { int w, h; uint16_t* px; uint8_t* a; };
struct Flake { float x, y, v, phase; int size; };
struct Spark { float x, y, vx, vy, life; };
enum Phase { PHASE_WAITING, PHASE_FLYING, PHASE_HOME };
struct Where { Phase phase; int stop; bool flying, crossing; float x, y, dx, t; };
struct Date { int year, month, day, hour, minute, second, weekday; };

#define HEX565(c) ((uint16_t)((((c) >> 8) & 0xF800) | (((c) >> 5) & 0x07E0) | (((c) >> 3) & 0x001F)))
static const uint16_t K_WHITE = 0xFFFF;
static const uint16_t K_CREAM = HEX565(0xFFF1DC);
static const uint16_t K_PINK  = HEX565(0xFFC9BF);
static const uint16_t K_GOLD  = HEX565(0xFFC93C);
static const uint16_t K_RED   = HEX565(0xE2323C);
static const uint16_t K_NAVY  = HEX565(0x0B1F3F);
static const uint16_t K_GREEN = HEX565(0x2F8F5B);
static const uint16_t K_STEEL = HEX565(0x2B4E80);
static const uint16_t BULBS[] = {HEX565(0xFFD24A), HEX565(0xFF6B5E), HEX565(0xFFFFFF), HEX565(0x7FE3FF)};

static const char* const MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
static const char* const DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

static uint16_t* scene;
static uint16_t* mapImg;
static uint16_t* bg;
static uint16_t* fb;
static uint16_t* shown;

enum Face { FACE_CALM, FACE_LAUGH, FACE_WINK, FACE_SMILE, FACES };
static Sprite santa[FACES], arm[3], sleigh[2], chimneyFront, logoSprite;

#define MAX_DIRTY 72
static Rect dirtyOld[MAX_DIRTY], dirtyNew[MAX_DIRTY];
static int dirtyOldN = 0, dirtyNewN = 0;

#define FLAKES 34
#define SPARKS 14
static Flake flakes[FLAKES];
static Spark sparks[SPARKS];

static int64_t clockMs = 0;
static uint32_t clockTick = 0;

static bool fastTrip = false;
static double fastSeconds = 0;
static uint32_t fastEndedAt = 0;
static float stopX[STOPS], stopY[STOPS];
static int litStops = 0;
static float santaX = CHIMNEY_X, santaY = CHIMNEY_Y, edgeShift = 0;
static float enterX = 0, enterY = 0;
static uint32_t enterAt = 0, hintAt = 0;
static bool faceRight = false;
#define TWINKLES 5
static int twinkle[TWINKLES];

#define CELLS 3
static char cellText[CELLS][2][64];

static bool touching = false, tapValid = false, tapEvent = false, pressEvent = false;
static int touchMisses = 0, downX = 0, downY = 0;
static uint32_t downAt = 0, lastPoll = 0, lastFrame = 0;

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float smooth(float a, float b, float v) {
  float t = clampf((v - a) / (b - a), 0, 1);
  return t * t * (3 - 2 * t);
}
static float easeOutBack(float t) {
  t = clampf(t, 0, 1) - 1;
  return 1 + 2 * t * t * t + t * t;
}
static float rnd(float a, float b) { return a + (b - a) * random(10000) / 10000.0f; }
static RGB mix(RGB a, RGB b, float t) { return RGB{lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t)}; }

static uint16_t dither565(RGB c, int x, int y) {
  float n = 0.06711056f * x + 0.00583715f * y;
  n = 52.9829189f * (n - (int)n);
  n -= (int)n;
  float n2 = n + 0.5f;
  if (n2 >= 1) n2 -= 1;
  int r = (int)(clampf(c.r, 0, 255) * (31.0f / 255.0f) + n);
  int g = (int)(clampf(c.g, 0, 255) * (63.0f / 255.0f) + n2);
  int b = (int)(clampf(c.b, 0, 255) * (31.0f / 255.0f) + n);
  if (r > 31) r = 31;
  if (g > 63) g = 63;
  if (b > 31) b = 31;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t blend565(uint16_t dst, uint16_t src, uint32_t a) {
  a = (a + 4) >> 3;
  uint32_t d = (dst | ((uint32_t)dst << 16)) & 0x07E0F81Fu;
  uint32_t s = (src | ((uint32_t)src << 16)) & 0x07E0F81Fu;
  d = (d + (((s - d) * a) >> 5)) & 0x07E0F81Fu;
  return (uint16_t)(d | (d >> 16));
}

static Rect clipRect(Rect a, Rect b) {
  Rect r = {max(a.x0, b.x0), max(a.y0, b.y0), min(a.x1, b.x1), min(a.y1, b.y1)};
  if (r.x1 < r.x0) r.x1 = r.x0;
  if (r.y1 < r.y0) r.y1 = r.y0;
  return r;
}

static SPI_HandleTypeDef hspi;

#define TX_PIXELS (SCR_W * 20)
alignas(32) static uint16_t txBuf[TX_PIXELS];

static uint32_t spiKernelHz(SPI_TypeDef* inst) {
  if (inst == SPI4 || inst == SPI5) {
    if ((RCC->D2CCIP1R & RCC_D2CCIP1R_SPI45SEL) == 0) return HAL_RCC_GetPCLK2Freq();
    return HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SPI45);
  }
  return HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SPI123);
}

static bool spiBegin() {
  SPI1.begin();
  SPI1.beginTransaction(SPISettings(SPI_HZ, MSBFIRST, SPI_MODE0));
  SPI1.transfer((uint8_t)0);
  SPI1.endTransaction();

  SPI_TypeDef* inst = (SPI_TypeDef*)pinmap_peripheral(digitalPinToPinName(PIN_SPI_SCK1), PinMap_SPI_SCLK);
  uint32_t kernel = spiKernelHz(inst);
  static const uint32_t PRESC[] = {SPI_BAUDRATEPRESCALER_2,  SPI_BAUDRATEPRESCALER_4,
                                   SPI_BAUDRATEPRESCALER_8,  SPI_BAUDRATEPRESCALER_16,
                                   SPI_BAUDRATEPRESCALER_32, SPI_BAUDRATEPRESCALER_64};
  int i = 2;
  if (kernel) {
    i = 0;
    while (i < 5 && (kernel >> (i + 1)) > SPI_HZ) i++;
  }

  memset(&hspi, 0, sizeof(hspi));
  hspi.Instance = inst;
  hspi.Init.Mode = SPI_MODE_MASTER;
  hspi.Init.Direction = SPI_DIRECTION_2LINES_TXONLY;
  hspi.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi.Init.NSS = SPI_NSS_SOFT;
  hspi.Init.BaudRatePrescaler = PRESC[i];
  hspi.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  hspi.Init.NSSPolarity = SPI_NSS_POLARITY_LOW;
  hspi.Init.FifoThreshold = SPI_FIFO_THRESHOLD_01DATA;
  hspi.Init.MasterSSIdleness = SPI_MASTER_SS_IDLENESS_00CYCLE;
  hspi.Init.MasterInterDataIdleness = SPI_MASTER_INTERDATA_IDLENESS_00CYCLE;
  hspi.Init.MasterReceiverAutoSusp = SPI_MASTER_RX_AUTOSUSP_DISABLE;
  hspi.Init.MasterKeepIOState = SPI_MASTER_KEEP_IO_STATE_ENABLE;
  hspi.Init.IOSwap = SPI_IO_SWAP_DISABLE;
  return HAL_SPI_Init(&hspi) == HAL_OK;
}

static void lcdCommand(uint8_t cmd, const uint8_t* data, int len) {
  digitalWrite(PIN_LCD_CS, LOW);
  digitalWrite(PIN_LCD_DC, LOW);
  HAL_SPI_Transmit(&hspi, &cmd, 1, 100);
  digitalWrite(PIN_LCD_DC, HIGH);
  if (len) HAL_SPI_Transmit(&hspi, const_cast<uint8_t*>(data), len, 100);
  digitalWrite(PIN_LCD_CS, HIGH);
}

static void lcdBegin() {
  pinMode(PIN_LCD_RST, OUTPUT);
  digitalWrite(PIN_LCD_RST, HIGH);
  delay(5);
  digitalWrite(PIN_LCD_RST, LOW);
  delay(20);
  digitalWrite(PIN_LCD_RST, HIGH);
  delay(150);

  static const uint8_t INIT[] = {
      0xF0, 1, 0xC3, 0xF0, 1, 0x96,
      0xB4, 1, 0x01, 0xB6, 3, 0x80, 0x22, 0x3B,
      0xE8, 8, 0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33,
      0xC1, 1, 0x06, 0xC2, 1, 0xA7, 0xC5, 1, 0x18,
      0xE0, 14, 0xF0, 0x09, 0x0B, 0x06, 0x04, 0x15, 0x2F, 0x54, 0x42, 0x3C, 0x17, 0x14, 0x18, 0x1B,
      0xE1, 14, 0xE0, 0x09, 0x0B, 0x06, 0x04, 0x03, 0x2B, 0x43, 0x42, 0x3B, 0x16, 0x14, 0x17, 0x1B,
      0xF0, 1, 0x3C, 0xF0, 1, 0x69,
  };
  lcdCommand(0x01, nullptr, 0);
  delay(150);
  lcdCommand(0x11, nullptr, 0);
  delay(130);
  for (size_t i = 0; i < sizeof(INIT); i += 2 + INIT[i + 1]) lcdCommand(INIT[i], &INIT[i + 2], INIT[i + 1]);

  uint8_t madctl = (CONNECTOR_RIGHT ? 0x60 : 0xA0) | (SCREEN_BGR ? 0x08 : 0x00);
  uint8_t format = 0x55;
  lcdCommand(0x36, &madctl, 1);
  lcdCommand(0x3A, &format, 1);
  lcdCommand(SCREEN_INVERT ? 0x21 : 0x20, nullptr, 0);
  lcdCommand(0x13, nullptr, 0);
  lcdCommand(0x29, nullptr, 0);
}

static void pollTouch();

static void sendBlock(const uint16_t* src, int stride, Rect r) {
  int w = r.x1 - r.x0, n = 0;
  for (int y = r.y0; y < r.y1; y++, src += stride) {
    memcpy(shown + y * SCR_W + r.x0, src, w * 2);
    for (int x = 0; x < w; x++) txBuf[n++] = __builtin_bswap16(src[x]);
  }
  uint8_t cols[4] = {(uint8_t)(r.x0 >> 8), (uint8_t)r.x0, (uint8_t)((r.x1 - 1) >> 8), (uint8_t)(r.x1 - 1)};
  uint8_t rows[4] = {(uint8_t)(r.y0 >> 8), (uint8_t)r.y0, (uint8_t)((r.y1 - 1) >> 8), (uint8_t)(r.y1 - 1)};
  lcdCommand(0x2A, cols, 4);
  lcdCommand(0x2B, rows, 4);
  lcdCommand(0x2C, (const uint8_t*)txBuf, n * 2);
  pollTouch();
}

static void flushFrom(const uint16_t* src, int stride, Rect r) {
  const int COLUMN = 72, CMD_COST = 70;
  for (int c0 = r.x0; c0 < r.x1; c0 += COLUMN) {
    int c1 = min(c0 + COLUMN, r.x1);
    Rect b = {0, 0, 0, 0};
    bool open = false;
    for (int y = r.y0; y <= r.y1; y++) {
      int x0 = c0, x1 = c1;
      if (y < r.y1) {
        const uint16_t* a = src + (y - r.y0) * stride - r.x0;
        const uint16_t* s = shown + y * SCR_W;
        while (x0 < x1 && a[x0] == s[x0]) x0++;
        if (x0 == x1) continue;
        while (a[x1 - 1] == s[x1 - 1]) x1--;
        if (open) {
          Rect u = {min(b.x0, x0), b.y0, max(b.x1, x1), y + 1};
          int joined = (u.x1 - u.x0) * (u.y1 - u.y0);
          int apart = (b.x1 - b.x0) * (b.y1 - b.y0) + (x1 - x0) + CMD_COST;
          if (joined <= apart && joined <= TX_PIXELS) {
            b = u;
            continue;
          }
        }
      }
      if (open) sendBlock(src + (b.y0 - r.y0) * stride + b.x0 - r.x0, stride, b);
      b = Rect{x0, y, x1, y + 1};
      open = true;
    }
  }
}

static void flushRect(Rect r) {
  const int BAND = 24;
  r = clipRect(r, Rect{0, 0, SCR_W, SCR_H});
  for (int y = r.y0; y < r.y1; y += BAND)
    flushFrom(fb + y * SCR_W + r.x0, SCR_W, Rect{r.x0, y, r.x1, min(y + BAND, r.y1)});
}

static void fillRect(uint16_t* buf, Rect r, uint16_t color) {
  r = clipRect(r, Rect{0, 0, SCR_W, SCR_H});
  for (int y = r.y0; y < r.y1; y++)
    for (int x = r.x0; x < r.x1; x++) buf[y * SCR_W + x] = color;
}

static void copyRect(uint16_t* dst, const uint16_t* src, Rect r) {
  r = clipRect(r, Rect{0, 0, SCR_W, SCR_H});
  for (int y = r.y0; y < r.y1; y++) memcpy(dst + y * SCR_W + r.x0, src + y * SCR_W + r.x0, (r.x1 - r.x0) * 2);
}

static inline void blendAt(uint16_t* buf, int x, int y, uint16_t color, int alpha) {
  if (x < 0 || y < 0 || x >= SCR_W || y >= SCR_H) return;
  uint16_t& p = buf[y * SCR_W + x];
  p = blend565(p, color, alpha);
}

static void fillRound(uint16_t* buf, Rect r, float radius, uint16_t color, int alpha) {
  float cx = (r.x0 + r.x1) / 2.0f, cy = (r.y0 + r.y1) / 2.0f;
  float hw = (r.x1 - r.x0) / 2.0f - radius, hh = (r.y1 - r.y0) / 2.0f - radius;
  for (int y = r.y0; y < r.y1; y++)
    for (int x = r.x0; x < r.x1; x++) {
      float qx = fabsf(x + 0.5f - cx) - hw, qy = fabsf(y + 0.5f - cy) - hh;
      float d = qx > 0 && qy > 0 ? sqrtf(qx * qx + qy * qy) : (qx > qy ? qx : qy);
      float c = clampf(radius + 0.5f - d, 0, 1);
      if (c > 0) blendAt(buf, x, y, color, (int)(alpha * c));
    }
}

static void drawSprite(uint16_t* buf, Rect clip, const Sprite& s, int x, int y, bool flip) {
  Rect r = clipRect(clip, clipRect(Rect{x, y, x + s.w, y + s.h}, Rect{0, 0, SCR_W, SCR_H}));
  for (int j = r.y0; j < r.y1; j++) {
    const uint16_t* px = s.px + (j - y) * s.w;
    const uint8_t* al = s.a + (j - y) * s.w;
    uint16_t* dst = buf + j * SCR_W;
    for (int i = r.x0; i < r.x1; i++) {
      int k = flip ? s.w - 1 - (i - x) : i - x;
      if (al[k] == 15) dst[i] = px[k];
      else if (al[k]) dst[i] = blend565(dst[i], px[k], al[k] * 17);
    }
  }
}

static uint32_t utf8Next(const char*& s) {
  uint8_t c = (uint8_t)*s++;
  if (c < 0x80) return c;
  int extra = c >= 0xF0 ? 3 : (c >= 0xE0 ? 2 : 1);
  uint32_t cp = c & (0x3F >> extra);
  while (extra-- && (*s & 0xC0) == 0x80) cp = (cp << 6) | (*s++ & 0x3F);
  return cp;
}

static const VGlyph* findGlyph(const VFont& f, uint32_t cp) {
  int lo = 0, hi = f.n - 1;
  while (lo <= hi) {
    int m = (lo + hi) / 2;
    if (f.g[m].cp == cp) return &f.g[m];
    if (f.g[m].cp < cp) lo = m + 1; else hi = m - 1;
  }
  return &f.g[0];
}

static int advance16(const VFont& f, const VGlyph* g) {
  return g->cp >= '0' && g->cp <= '9' ? findGlyph(f, '0')->adv16 : g->adv16;
}

static int textWidth(const VFont& f, const char* s) {
  int w = 0;
  while (*s) w += advance16(f, findGlyph(f, utf8Next(s)));
  return (w + 15) / 16;
}

static void drawText(uint16_t* buf, const VFont& f, int x, int top, const char* s, uint16_t color) {
  int x16 = x * 16;
  while (*s) {
    const VGlyph* g = findGlyph(f, utf8Next(s));
    int adv = advance16(f, g);
    int gx = (x16 + (adv - g->adv16) / 2 + 8) / 16 + g->xo, gy = top + f.ascent + g->yo, stride = (g->w + 1) / 2;
    x16 += adv;
    for (int j = 0; j < g->h; j++) {
      const uint8_t* src = f.bmp + g->off + j * stride;
      for (int i = 0; i < g->w; i++) {
        int v = (i & 1) ? (src[i / 2] & 15) : (src[i / 2] >> 4);
        if (v) blendAt(buf, gx + i, gy + j, color, v * 17);
      }
    }
  }
}

static void drawCentered(uint16_t* buf, const VFont& f, int cx, int top, const char* s, uint16_t color) {
  drawText(buf, f, cx - textWidth(f, s) / 2, top, s, color);
}

static void fitText(const VFont& f, char* s, int maxW) {
  size_t len = strlen(s);
  while (textWidth(f, s) > maxW && len > 0) {
    do len--; while (len > 0 && (s[len] & 0xC0) == 0x80);
    while (len > 0 && s[len - 1] == ' ') len--;
    strcpy(s + len, "\xE2\x80\xA6");
  }
}

static void addDirty(Rect* list, int& n, Rect r) {
  r = clipRect(r, Rect{0, 0, SCR_W, SCR_H});
  if (r.x1 == r.x0 || r.y1 == r.y0) return;
  if (n < MAX_DIRTY) {
    list[n++] = r;
    return;
  }
  Rect& l = list[n - 1];
  l = Rect{min(l.x0, r.x0), min(l.y0, r.y0), max(l.x1, r.x1), max(l.y1, r.y1)};
}
static void markNew(Rect r) { addDirty(dirtyNew, dirtyNewN, r); }
static void markChanged(Rect r) { addDirty(dirtyOld, dirtyOldN, r); }

static void beginFrame(const uint16_t* base) {
  for (int i = 0; i < dirtyOldN; i++) copyRect(fb, base, dirtyOld[i]);
}

static void endFrame() {
  for (int i = 0; i < dirtyNewN; i++) {
    Rect u = dirtyNew[i];
    for (int k = 0; k < dirtyOldN; k++) {
      Rect& o = dirtyOld[k];
      Rect both = clipRect(u, o);
      if (both.x1 == both.x0 || both.y1 == both.y0 || (o.x1 - o.x0) * (o.y1 - o.y0) < 2000) continue;
      if ((u.x1 - u.x0) * (u.y1 - u.y0) < 2000) continue;
      u = Rect{min(u.x0, o.x0), min(u.y0, o.y0), max(u.x1, o.x1), max(u.y1, o.y1)};
      o = Rect{0, 0, 0, 0};
    }
    flushRect(u);
  }
  for (int i = 0; i < dirtyOldN; i++) flushRect(dirtyOld[i]);
  memcpy(dirtyOld, dirtyNew, sizeof(Rect) * dirtyNewN);
  dirtyOldN = dirtyNewN;
  dirtyNewN = 0;
}

static void showWhole(const uint16_t* img) {
  memcpy(fb, img, SCR_W * SCR_H * 2);
  flushRect(Rect{0, 0, SCR_W, SCR_H});
  dirtyOldN = dirtyNewN = 0;
}

static void resetFlakes() {
  for (int i = 0; i < FLAKES; i++) {
    int size = i % 3 == 0 ? 2 : 1;
    flakes[i] = Flake{rnd(0, SCR_W), rnd(0, SCR_H), size == 2 ? rnd(30, 42) : rnd(16, 28), rnd(0, 6.28f), size};
  }
}

static void drawFlakes(float dt, int bottom) {
  for (int i = 0; i < FLAKES; i++) {
    Flake& f = flakes[i];
    f.y += f.v * dt;
    f.phase += dt * 1.6f;
    if (f.y > bottom - 3) {
      f.y = -3;
      f.x = rnd(0, SCR_W);
    }
    int x = (int)(f.x + sinf(f.phase) * 5), y = (int)f.y, n = f.size + 1;
    for (int j = 0; j < n; j++)
      for (int k = 0; k < n; k++) blendAt(fb, x + k, y + j, K_WHITE, n == 2 ? 190 : ((j != 1 && k != 1) ? 110 : 240));
    markNew(Rect{x, y, x + n, y + n});
  }
}

static void halt(const char* why) {
  pinMode(LEDR, OUTPUT);
  for (;;) {
    Serial.println(why);
    digitalWrite(LEDR, LOW);
    delay(250);
    digitalWrite(LEDR, HIGH);
    delay(750);
  }
}

static void* allocBytes(size_t n) {
  void* p = SDRAM.malloc(n);
  if (!p) halt("SDRAM allocation failed");
  return p;
}

static Sprite unpack(const Packed& p) {
  int n = p.w * p.h, at = 0;
  Sprite s = {p.w, p.h, (uint16_t*)allocBytes(n * 2), (uint8_t*)allocBytes(n)};
  const uint8_t* d = p.data;
  while (at < n) {
    int c = *d++;
    bool run = c >= 128;
    int count = run ? c - 126 : c + 1;
    uint8_t a = 0;
    uint16_t color = 0;
    for (int i = 0; i < count && at < n; i++, at++) {
      if (i == 0 || !run) {
        a = *d++;
        color = 0;
        if (a) {
          color = (uint16_t)((d[0] << 8) | d[1]);
          d += 2;
        }
      }
      s.a[at] = a;
      s.px[at] = color;
    }
  }
  return s;
}

static Sprite withFace(const Sprite& base, const Packed& face) {
  Sprite f = unpack(face), s = {base.w, base.h, nullptr, nullptr};
  s.px = (uint16_t*)allocBytes(s.w * s.h * 2);
  s.a = (uint8_t*)allocBytes(s.w * s.h);
  memcpy(s.px, base.px, s.w * s.h * 2);
  memcpy(s.a, base.a, s.w * s.h);
  for (int y = 0; y < f.h; y++) {
    memcpy(s.px + (FACE_Y + y) * s.w + FACE_X, f.px + y * f.w, f.w * 2);
    memcpy(s.a + (FACE_Y + y) * s.w + FACE_X, f.a + y * f.w, f.w);
  }
  return s;
}

static const Rect ALL = {0, 0, SCR_W, SCR_H};

static void renderScene() {
  for (int y = 0; y < SCR_H; y++) {
    RGB c = mix(RGB{9, 22, 54}, RGB{58, 98, 160}, powf(y / 260.0f, 1.3f));
    for (int x = 0; x < SCR_W; x++) scene[y * SCR_W + x] = dither565(c, x, y);
  }
  for (int i = 0; i < 90; i++) {
    int x = random(SCR_W), y = random(190), bright = random(90, 255) * (230 - y) / 230;
    blendAt(scene, x, y, K_WHITE, bright);
    if (i % 7 == 0) {
      blendAt(scene, x - 1, y, K_WHITE, bright / 3);
      blendAt(scene, x + 1, y, K_WHITE, bright / 3);
      blendAt(scene, x, y - 1, K_WHITE, bright / 3);
      blendAt(scene, x, y + 1, K_WHITE, bright / 3);
    }
  }
  drawSprite(scene, ALL, unpack(IMG_MOON), 412, 12, false);
  drawSprite(scene, ALL, unpack(IMG_HILLS), 0, SCR_H - IMG_HILLS.h, false);
  drawSprite(scene, ALL, unpack(IMG_CHIMNEY_BACK), CHIMNEY_X - IMG_CHIMNEY_BACK.w / 2, CHIMNEY_Y - 12, false);
  drawSprite(scene, ALL, chimneyFront, CHIMNEY_X - chimneyFront.w / 2, CHIMNEY_Y, false);
}

static float mapX(float lng) {
  float d = lng - MAP_LNG0;
  while (d < 0) d += 360;
  while (d >= 360) d -= 360;
  return d * MAP_W / 360.0f;
}
static float mapY(float lat) {
  return MAP_EQ - MAP_W / 6.2831853f * 1.25f * logf(tanf(0.78539816f + 0.4f * lat * 0.01745329f));
}
static float mapLat(float y) {
  return (atanf(expf((MAP_EQ - y) * 6.2831853f / MAP_W / 1.25f)) - 0.78539816f) / 0.4f * 57.29578f;
}

static void renderMap() {
  uint8_t* cell = (uint8_t*)allocBytes(MAP_W * MAP_H);
  const uint8_t* d = MAP_DATA;
  for (int at = 0; at < MAP_W * MAP_H;) {
    int c = *d++;
    if (c >= 128) {
      memset(cell + at, *d++, c - 126);
      at += c - 126;
    } else {
      memcpy(cell + at, d, c + 1);
      d += c + 1;
      at += c + 1;
    }
  }
  for (int y = 0; y < MAP_H; y++) {
    float lat = mapLat(y + 0.5f), north = fabsf(lat);
    RGB green = mix(RGB{92, 172, 96}, RGB{40, 128, 92}, smooth(5, 48, north));
    static int column[MAP_W];
    memset(column, 0, sizeof(column));
    for (int j = -2; j <= 2; j++) {
      const uint8_t* row = cell + constrain(y + j, 0, MAP_H - 1) * MAP_W;
      for (int x = 0; x < MAP_W; x++) column[x] += row[x] >> 4;
    }
    RGB sea = mix(RGB{20, 64, 116}, RGB{12, 36, 78}, smooth(10, 80, north));
    for (int x = 0; x < MAP_W; x++) {
      int v = cell[y * MAP_W + x], near = 0;
      for (int i = -2; i <= 2; i++) near += column[(x + i + MAP_W) % MAP_W];
      float snow = lat + 2.6f * sinf(x * 0.061f) + 1.7f * sinf(x * 0.17f + 1);
      RGB land = mix(green, RGB{236, 244, 252}, smooth(50, 67, snow));
      RGB water = mix(sea, RGB{70, 136, 186}, 0.55f * near / (25 * 15.0f));
      RGB ground = mix(land, RGB{24, 78, 70}, (v & 15) / 15.0f * 0.42f);
      mapImg[y * SCR_W + x] = dither565(mix(water, ground, (v >> 4) / 15.0f), x, y);
    }
  }
  drawSprite(mapImg, ALL, unpack(IMG_HOUSE), 438, 8, false);

  for (int x = 0; x < SCR_W; x++) {
    float top = 250.5f + 1.6f * sinf(x * 0.021f) + 1.1f * sinf(x * 0.053f + 1);
    float edge = 258.0f + 2.6f * sinf(x * 0.062f + 0.6f) + 1.8f * sinf(x * 0.131f + 2) + 1.2f * sinf(x * 0.029f);
    for (int y = 246; y < SCR_H; y++) {
      uint16_t& p = mapImg[y * SCR_W + x];
      RGB red = mix(RGB{204, 40, 50}, RGB{158, 22, 38}, (y - 256) / 64.0f);
      float shade = clampf(1 - (y - edge) / 4.0f, 0, 1) * 0.35f;
      if (y >= 256 || y > edge) p = dither565(mix(red, RGB{90, 8, 20}, shade), x, y);
      blendAt(mapImg, x, y, HEX565(0xCFE0F0), (int)(255 * min(clampf(y + 1 - top, 0, 1), clampf(edge + 1 - y, 0, 1))));
      blendAt(mapImg, x, y, K_WHITE, (int)(255 * min(clampf(y + 1 - top, 0, 1), clampf(edge - 1.5f - y, 0, 1))));
    }
  }
}

static int32_t daysFrom(int y, int m, int d) {
  y -= m <= 2;
  int era = y / 400, yoe = y - era * 400;
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static Date toDate(int64_t seconds) {
  int32_t days = (int32_t)(seconds / 86400), rest = (int32_t)(seconds % 86400);
  int32_t z = days + 719468, era = z / 146097, doe = z - era * 146097;
  int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  int mp = (5 * doy + 2) / 153, month = mp < 10 ? mp + 3 : mp - 9;
  return Date{(int)(yoe + era * 400 + (month <= 2)), month, (int)(doy - (153 * mp + 2) / 5 + 1),
              (int)(rest / 3600), (int)(rest / 60 % 60), (int)(rest % 60), (int)((days + 4) % 7)};
}

static int64_t buildSeconds() {
  static const char NAMES[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *d = __DATE__, *t = __TIME__;
  int month = 1;
  while (month < 12 && strncmp(d, NAMES + (month - 1) * 3, 3) != 0) month++;
  return (int64_t)daysFrom(atoi(d + 7), month, atoi(d + 4)) * 86400 + atoi(t) * 3600 + atoi(t + 3) * 60 + atoi(t + 6);
}

static void tickClock() {
  uint32_t now = millis();
  clockMs += (uint32_t)(now - clockTick);
  clockTick = now;
}

static void setClockMs(int64_t ms) {
  clockMs = ms;
  clockTick = millis();
}

static bool readBoardClock() {
  int64_t t = (int64_t)time(NULL), built = buildSeconds();
  bool ok = t >= built;
  setClockMs((ok ? t : built) * 1000);
  return ok;
}

#define TRIP_SECONDS (ROUTE[STOPS - 1].at)

static double routeSeconds() {
  int64_t utcMs = clockMs - (int64_t)UTC_OFFSET_HOURS * 3600000;
  int year = toDate(utcMs / 1000).year;
  int64_t takeoff = (int64_t)daysFrom(year, 12, 24) * 86400 + 10 * 3600;
  return (utcMs - takeoff * 1000) / 1000.0;
}

static void placeStops() {
  for (int i = 0; i < STOPS; i++) {
    stopX[i] = mapX(ROUTE[i].lng / 100.0f);
    stopY[i] = clampf(mapY(ROUTE[i].lat / 100.0f), 4, MAP_BOTTOM - 5);
  }
  stopX[0] = stopX[STOPS - 1] = HOME_X;
  stopY[0] = stopY[STOPS - 1] = HOME_Y;
}

static float wrapDx(float from, float to) {
  float d = to - from;
  if (d > SCR_W / 2) d -= SCR_W;
  if (d < -SCR_W / 2) d += SCR_W;
  return d;
}

static Where whereIs(double s) {
  Where w = {PHASE_WAITING, 0, false, false, HOME_X, HOME_Y, 0, 0};
  if (s < 0) return w;
  if (s >= TRIP_SECONDS) {
    w.phase = PHASE_HOME;
    w.stop = STOPS - 1;
    return w;
  }
  int lo = 0, hi = STOPS - 1;
  while (hi - lo > 1) {
    int m = (lo + hi) / 2;
    if (ROUTE[m].at <= s) lo = m; else hi = m;
  }
  w.phase = PHASE_FLYING;
  w.stop = lo;
  w.x = stopX[lo];
  w.y = stopY[lo];
  double leaves = ROUTE[lo].at + (lo ? STOP_SECONDS : 0);
  w.dx = wrapDx(w.x, stopX[lo + 1]);
  if (s < leaves) return w;
  w.flying = true;
  w.t = (float)((s - leaves) / (ROUTE[lo + 1].at - leaves));
  w.crossing = fabsf(stopX[lo + 1] - w.x) > SCR_W / 2;
  w.x += w.dx * w.t;
  w.y = lerpf(w.y, stopY[lo + 1], w.t);
  if (w.x < 0) w.x += SCR_W;
  if (w.x >= SCR_W) w.x -= SCR_W;
  return w;
}

static uint64_t presentsAt(const Where& w) {
  if (w.phase == PHASE_WAITING) return 0;
  uint64_t a = ROUTE[w.stop].presents;
  if (!w.flying) return a;
  return a + (uint64_t)((double)(ROUTE[w.stop + 1].presents - a) * w.t);
}

static void lightStop(int i) {
  if (i < 1 || i >= STOPS - 1) return;
  int x = (int)stopX[i], y = (int)stopY[i];
  Rect changed = {x - 1, y - 1, x + 3, y + 3};
  if (i > 1 && fabsf(stopX[i] - stopX[i - 1]) < SCR_W / 2) {
    float ax = stopX[i - 1] + 0.5f, ay = stopY[i - 1] + 0.5f, dx = stopX[i] - stopX[i - 1], dy = stopY[i] - stopY[i - 1];
    int n = (int)(max(fabsf(dx), fabsf(dy)) / 3);
    for (int k = 1; k < n; k++) blendAt(bg, (int)(ax + dx * k / n), (int)(ay + dy * k / n), K_GOLD, 130);
    changed = Rect{(int)min(ax, ax + dx) - 2, (int)min(ay, ay + dy) - 2, (int)max(ax, ax + dx) + 4, (int)max(ay, ay + dy) + 4};
  }
  uint16_t color = BULBS[i % 4];
  for (int j = -1; j <= 2; j++)
    for (int k = -1; k <= 2; k++) {
      bool core = j >= 0 && j < 2 && k >= 0 && k < 2, corner = (j == -1 || j == 2) && (k == -1 || k == 2);
      blendAt(bg, x + k, y + j, color, core ? 255 : (corner ? 30 : 95));
    }
  markChanged(changed);
}

static void paintBulb(int i, uint16_t color) {
  int x = (int)stopX[i], y = (int)stopY[i];
  fillRect(bg, Rect{x, y, x + 2, y + 2}, color);
  markChanged(Rect{x, y, x + 2, y + 2});
}

static void clearLights() {
  memcpy(bg, mapImg, SCR_W * SCR_H * 2);
  litStops = 0;
  for (int i = 0; i < TWINKLES; i++) twinkle[i] = 0;
  markChanged(Rect{0, 0, SCR_W, MAP_BOTTOM});
}

static void updateLights(const Where& w) {
  int want = w.phase == PHASE_WAITING ? 0 : w.stop + 1;
  if (want < litStops) clearLights();
  while (litStops < want) lightStop(litStops++);

  static uint32_t last = 0;
  static int slot = 0;
  if (litStops < 4 || millis() - last < 120) return;
  last = millis();
  slot = (slot + 1) % TWINKLES;
  if (twinkle[slot]) paintBulb(twinkle[slot], BULBS[twinkle[slot] % 4]);
  twinkle[slot] = random(1, min(litStops, STOPS - 1));
  paintBulb(twinkle[slot], BULBS[twinkle[slot] % 4] == K_WHITE ? K_GOLD : K_WHITE);
}

static void drawMarker(float x, float y) {
  float pulse = 0.5f + 0.5f * sinf(millis() * 0.006f);
  for (int j = -8; j <= 8; j++)
    for (int i = -8; i <= 8; i++) {
      float r = sqrtf(i * i + j * j), ring = clampf(1.2f - fabsf(r - 5.0f - 2.0f * pulse), 0, 1);
      int px = (int)x + i, py = (int)y + j;
      if (ring > 0) blendAt(fb, px, py, K_WHITE, (int)(ring * (220 - 130 * pulse)));
      if (r < 4.5f) blendAt(fb, px, py, r < 3.2f ? K_RED : K_WHITE, (int)(255 * clampf(4.5f - r, 0, 1)));
    }
  markNew(Rect{(int)x - 8, (int)y - 8, (int)x + 9, (int)y + 9});
}

static void updateSparks(float dt, bool active) {
  static float wait = 0;
  wait -= dt;
  for (int i = 0; i < SPARKS; i++) {
    Spark& s = sparks[i];
    if (s.life <= 0 && active && wait <= 0) {
      wait = 0.07f;
      float back = faceRight ? -1 : 1;
      s = Spark{santaX + back * rnd(40, 52), santaY + rnd(6, 20), back * rnd(14, 34), rnd(-4, 12), 1};
    }
    if (s.life <= 0) continue;
    s.life -= dt * 1.3f;
    s.x += s.vx * dt;
    s.y += s.vy * dt;
    if (s.life <= 0 || s.y > MAP_BOTTOM - 4) {
      s.life = 0;
      continue;
    }
    int x = (int)s.x, y = (int)s.y, a = (int)(255 * min(1.0f, s.life * 1.6f));
    uint16_t c = i % 3 ? K_GOLD : K_WHITE;
    blendAt(fb, x, y, c, a);
    blendAt(fb, x - 1, y, c, a / 2);
    blendAt(fb, x + 1, y, c, a / 2);
    blendAt(fb, x, y - 1, c, a / 2);
    blendAt(fb, x, y + 1, c, a / 2);
    markNew(Rect{x - 1, y - 1, x + 2, y + 2});
  }
}

static void drawSleigh(const Where& w, float dt) {
  const int HW = sleigh[0].w / 2, HH = sleigh[0].h / 2;
  float want = w.crossing ? 0 : clampf(w.x, HW + 1, SCR_W - HW - 1) - w.x;
  edgeShift += (want - edgeShift) * (1 - expf(-dt / 0.18f));
  float x = w.x + edgeShift, y = clampf(w.y - HH - 4, HH + 2, MAP_BOTTOM - HH - 2);

  float e = (millis() - enterAt) / (float)SLEIGH_ENTER_MS;
  if (e < 1) {
    e = smooth(0, 1, e);
    if (fabsf(x - enterX) > 2) faceRight = x > enterX;
    x = lerpf(enterX, x, e);
    y = lerpf(enterY, y, e) - sinf(e * 3.1416f) * 26;
    y = clampf(y, HH + 2, MAP_BOTTOM - HH - 2);
  } else if (w.phase == PHASE_FLYING) {
    if (fabsf(w.dx) > 1.5f) faceRight = w.dx > 0;
  } else {
    faceRight = true;
  }
  santaX = x;
  santaY = y;

  bool moving = w.phase == PHASE_FLYING || e < 1;
  if (w.phase == PHASE_FLYING && e >= 1) drawMarker(w.x, w.y);
  updateSparks(dt, moving);
  int px = (int)lroundf(x) - HW, py = (int)lroundf(y + (moving ? sinf(millis() * 0.005f) * 2 : 0)) - HH;
  const Sprite& s = sleigh[moving ? (millis() / 130) % 2 : 0];
  for (int k = -1; k <= 1; k++) {
    int sx = px + k * SCR_W;
    if (sx >= SCR_W || sx + s.w <= 0) continue;
    drawSprite(fb, Rect{0, 0, SCR_W, MAP_BOTTOM}, s, sx, py, faceRight);
    markNew(Rect{sx, py, sx + s.w, min(py + s.h, MAP_BOTTOM)});
  }
}

static void drawHint() {
  if (millis() - hintAt > 6000) return;
  const char* s = fastTrip ? "Tap to return to real time" : "Tap the map for a fast trip";
  Rect r = {10, 216, 10 + textWidth(FONT_SMALL, s) + 22, 240};
  fillRound(fb, r, 12, K_NAVY, 215);
  drawText(fb, FONT_SMALL, r.x0 + 11, r.y0 + 3, s, K_CREAM);
  markNew(r);
}

static const Rect CELL[CELLS] = {{12, 264, 234, 318}, {240, 264, 382, 318}, {388, 264, 470, 318}};

static void drawCell(int i, const char* label, const char* value) {
  if (strcmp(cellText[i][0], label) == 0 && strcmp(cellText[i][1], value) == 0) return;
  strncpy(cellText[i][0], label, 63);
  strncpy(cellText[i][1], value, 63);
  Rect r = CELL[i];
  int w = r.x1 - r.x0;
  char a[68], b[68];
  strcpy(a, cellText[i][0]);
  strcpy(b, cellText[i][1]);
  const VFont* f = i == 1 ? &FONT_MID : &FONT_CITY;
  if (textWidth(*f, b) > w) f = &FONT_MID;
  fitText(FONT_SMALL, a, w);
  fitText(*f, b, w);
  copyRect(fb, mapImg, r);
  int ax = i == 2 ? r.x1 - textWidth(FONT_SMALL, a) : r.x0, bx = i == 2 ? r.x1 - textWidth(*f, b) : r.x0;
  drawText(fb, FONT_SMALL, ax, r.y0 + 1, a, K_PINK);
  drawText(fb, *f, bx, r.y0 + 44 - f->ascent, b, K_WHITE);
  flushRect(r);
}

static void formatThousands(uint64_t v, char* out) {
  char tmp[32];
  int n = 0, digits = 0;
  do {
    if (digits && digits % 3 == 0) tmp[n++] = ',';
    tmp[n++] = '0' + (int)(v % 10);
    v /= 10;
    digits++;
  } while (v);
  for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
  out[n] = 0;
}

static void updatePanel(const Where& w, double s) {
  char label[96], value[64];
  if (w.phase == PHASE_WAITING) {
    drawCell(0, "Santa is getting ready at the", "North Pole");
    int32_t left = (int32_t)ceil(-s), d = left / 86400, h = left / 3600 % 24, m = left / 60 % 60;
    if (d > 9) snprintf(value, sizeof(value), "%d days %d h", (int)d, (int)h);
    else if (d) snprintf(value, sizeof(value), "%d d %d h %d m", (int)d, (int)h, (int)m);
    else snprintf(value, sizeof(value), "%02d:%02d:%02d", (int)h, (int)m, (int)(left % 60));
    drawCell(1, "Takes off in", value);
  } else {
    if (w.phase == PHASE_HOME) {
      drawCell(0, "Santa is back home", "Merry Christmas!");
    } else if (w.flying && w.stop == STOPS - 2) {
      drawCell(0, "Heading home to the", "North Pole");
    } else {
      const Stop& to = ROUTE[w.flying ? w.stop + 1 : w.stop];
      snprintf(label, sizeof(label), "%s %s", w.flying || fastTrip ? "Flying to" : "Delivering in", to.region);
      bool fits = textWidth(FONT_SMALL, label) <= CELL[0].x1 - CELL[0].x0;
      drawCell(0, fits ? label : to.region, to.city);
    }
    static uint32_t last = 0;
    if (millis() - last > 100 || w.phase == PHASE_HOME) {
      last = millis();
      formatThousands(presentsAt(w), value);
      drawCell(1, "Gifts delivered", value);
    }
  }

  int64_t local = clockMs / 1000;
  if (fastTrip) {
    int year = toDate(local).year;
    local = (int64_t)daysFrom(year, 12, 24) * 86400 + (10 + UTC_OFFSET_HOURS) * 3600 + (int32_t)min(s, (double)TRIP_SECONDS);
  }
  Date t = toDate(local);
  snprintf(value, sizeof(value), "%d:%02d", t.hour, t.minute);
  if (fastTrip) snprintf(label, sizeof(label), "Fast trip");
  else snprintf(label, sizeof(label), "%s %d", MONTHS[t.month - 1], t.day);
  drawCell(2, label, value);
}

static void touchBegin() {
  pinMode(PIN_TOUCH_RST, OUTPUT);
  digitalWrite(PIN_TOUCH_RST, LOW);
  delay(10);
  digitalWrite(PIN_TOUCH_RST, HIGH);
  Wire.begin();
  Wire.setClock(400000);
}
static bool readTouch(int& x, int& y) {
  Wire.beginTransmission(TOUCH_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom(TOUCH_ADDR, 5) != 5) return false;
  uint8_t d[5];
  for (int i = 0; i < 5; i++) d[i] = Wire.read();
  int fingers = d[0] & 0x0F, event = d[1] >> 6;
  if (fingers == 0 || fingers > 2 || event == 1 || event == 3) return false;
  int px = ((d[1] & 0x0F) << 8) | d[2], py = ((d[3] & 0x0F) << 8) | d[4];
  x = constrain(CONNECTOR_RIGHT ? py : SCR_W - 1 - py, 0, SCR_W - 1);
  y = constrain(CONNECTOR_RIGHT ? SCR_H - 1 - px : px, 0, SCR_H - 1);
  return true;
}

static void pollTouch() {
  uint32_t now = millis();
  if (now - lastPoll < 8) return;
  lastPoll = now;
  int x = 0, y = 0;
  bool down = readTouch(x, y);
  if (!down && touching && ++touchMisses < 3) return;
  if (down) touchMisses = 0;
  if (!down) {
    if (touching && tapValid && now - downAt < TAP_MAX_MS) tapEvent = true;
    touching = false;
  } else if (!touching) {
    touching = tapValid = pressEvent = true;
    downX = x;
    downY = y;
    downAt = now;
  } else if (abs(x - downX) > TAP_MAX_MOVE || abs(y - downY) > TAP_MAX_MOVE) {
    tapValid = false;
  }
}

static bool takeTap() {
  bool t = tapEvent;
  tapEvent = pressEvent = false;
  return t;
}

#define COLUMNS 3
static const int COL_X[COLUMNS] = {134, 286, 392}, COL_W[COLUMNS] = {176, 92, 92};
static const Rect READY_BTN = {160, 250, 320, 296};

static Rect clockButton(int column, bool up) {
  int x0 = COL_X[column] - COL_W[column] / 2, y0 = up ? 80 : 190;
  return Rect{x0, y0, x0 + COL_W[column], y0 + 42};
}

static bool inside(Rect r, int x, int y) { return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1; }

static void drawClockScreen(const uint16_t* base, int pressed) {
  memcpy(fb, base, SCR_W * SCR_H * 2);
  fillRound(fb, Rect{14, 10, SCR_W - 14, SCR_H - 10}, 20, K_NAVY, 246);
  drawCentered(fb, FONT_BIG, SCR_W / 2, 18, "Is the time right?", K_CREAM);
  Date t = toDate(clockMs / 1000);
  char s[32];
  for (int c = 0; c < COLUMNS; c++) {
    for (int up = 0; up < 2; up++) {
      Rect r = clockButton(c, up);
      fillRound(fb, r, 12, pressed == c * 2 + up ? K_RED : K_STEEL, 255);
      int cx = (r.x0 + r.x1) / 2, cy = (r.y0 + r.y1) / 2;
      for (int j = -5; j <= 5; j++) {
        int half = up ? j + 5 : 5 - j;
        for (int i = -half; i <= half; i++) blendAt(fb, cx + i, cy + j, K_WHITE, 255);
      }
    }
    if (c == 0) {
      snprintf(s, sizeof(s), "%s, %s %d", DAYS[t.weekday], MONTHS[t.month - 1], t.day);
      drawCentered(fb, FONT_CITY, COL_X[c], 126, s, K_WHITE);
      snprintf(s, sizeof(s), "%d", t.year);
      drawCentered(fb, FONT_SMALL, COL_X[c], 159, s, K_PINK);
    } else {
      snprintf(s, sizeof(s), "%02d", c == 1 ? t.hour : t.minute);
      drawCentered(fb, FONT_NUM, COL_X[c], 131, s, K_WHITE);
    }
  }
  drawCentered(fb, FONT_NUM, (COL_X[1] + COL_X[2]) / 2, 129, ":", K_WHITE);
  fillRound(fb, READY_BTN, 23, pressed == 99 ? K_RED : K_GREEN, 255);
  drawCentered(fb, FONT_CITY, SCR_W / 2, READY_BTN.y0 + 7, "Done", K_WHITE);
  flushRect(Rect{0, 0, SCR_W, SCR_H});
}

static void stepClock(int column, int dir) {
  int64_t s = clockMs / 1000;
  Date t = toDate(s);
  if (column == 0) s += dir * 86400;
  if (column == 1) s += ((t.hour + dir + 24) % 24 - t.hour) * 3600;
  if (column == 2) s += ((t.minute + dir + 60) % 60 - t.minute) * 60 - t.second;
  setClockMs(s * 1000);
}

static void lightUp() {
  static bool done = false;
  if (done) return;
  done = true;
  for (int i = 1; i <= 5; i++) {
    analogWrite(PIN_LCD_BL, BRIGHTNESS * i / 5);
    delay(12);
  }
}

static void askClock(const uint16_t* base) {
  int pressed = -1, minute = -1;
  uint32_t repeatAt = 0;
  bool redraw = true;
  takeTap();
  for (;;) {
    tickClock();
    pollTouch();
    if (pressEvent) {
      pressEvent = false;
      pressed = inside(READY_BTN, downX, downY) ? 99 : -1;
      for (int c = 0; c < COLUMNS; c++)
        for (int up = 0; up < 2; up++)
          if (inside(clockButton(c, up), downX, downY)) pressed = c * 2 + up;
      if (pressed >= 0 && pressed != 99) stepClock(pressed / 2, pressed % 2 ? 1 : -1);
      repeatAt = millis() + 450;
      redraw = true;
    } else if (touching && pressed >= 0 && pressed != 99 && (int32_t)(millis() - repeatAt) >= 0) {
      stepClock(pressed / 2, pressed % 2 ? 1 : -1);
      repeatAt = millis() + 110;
      redraw = true;
    }
    if (!touching && pressed >= 0) {
      if (pressed == 99) break;
      pressed = -1;
      redraw = true;
    }
    int m = (int)(clockMs / 60000);
    if (redraw || m != minute) {
      redraw = false;
      minute = m;
      drawClockScreen(base, pressed);
      lightUp();
    }
    delay(4);
  }
  set_time((time_t)(clockMs / 1000));
  takeTap();
}

static bool between(float t, float a, float b) { return t >= a && t < b; }

static void playIntro() {
  const float LAUGH = 0.25f, WINK = 1.15f, LEAVE = 1.65f, END = 1.9f;
  const int PUFFS = 20;
  Spark puff[PUFFS];
  for (int i = 0; i < PUFFS; i++)
    puff[i] = Spark{CHIMNEY_X + rnd(-90, 90), CHIMNEY_Y + 2.0f, rnd(-170, 170), rnd(-330, -120), rnd(2, 5)};
  drawSprite(scene, ALL, logoSprite, 8, 6, false);
  showWhole(scene);
  lightUp();
  resetFlakes();
  takeTap();
  uint32_t start = millis(), last = start;
  for (;;) {
    pollTouch();
    uint32_t now = millis();
    if (now - last < 16) continue;
    float dt = min((now - last) / 1000.0f, 0.1f), t = (now - start) / 1000.0f;
    last = now;
    if (t > END || tapEvent) break;

    beginFrame(scene);
    float hidden = 1 - easeOutBack(t / 0.38f);
    if (t > LEAVE) hidden = powf(clampf((t - LEAVE) / 0.22f, 0, 1), 2.0f);
    float bounce = between(t, LAUGH + 0.15f, WINK) ? 6 * fabsf(sinf((t - LAUGH - 0.15f) * 12.6f)) : 0;
    Face face = t < WINK ? FACE_LAUGH : (t < WINK + 0.4f ? FACE_WINK : FACE_SMILE);

    int top = SANTA_Y + (int)(hidden * 236) - (int)bounce, left = CHIMNEY_X - santa[0].w / 2;
    Rect mouth = {0, 0, SCR_W, CHIMNEY_Y + 18};
    static const int WAVE[] = {0, 1, 2, 1};
    const Sprite& a = arm[t < LAUGH || t > LEAVE ? 0 : WAVE[(int)(t * 10) % 4]];
    int ax = left + 160 - 34, ay = top + 214 - 128;
    drawSprite(fb, mouth, a, ax, ay, false);
    drawSprite(fb, mouth, santa[face], left, top, false);
    markNew(clipRect(mouth, Rect{left, min(top, ay), max(ax + a.w, left + santa[0].w), SCR_H}));
    drawSprite(fb, mouth, chimneyFront, CHIMNEY_X - chimneyFront.w / 2, CHIMNEY_Y, false);

    if (between(t, LAUGH, LEAVE)) {
      const char* s = t < LAUGH + 0.2f ? "Ho," : (t < LAUGH + 0.4f ? "Ho, ho," : "Ho, ho, ho!");
      const int X = 34, Y = 148;
      drawText(fb, FONT_BIG, X + 2, Y + 2, s, K_NAVY);
      drawText(fb, FONT_BIG, X, Y, s, K_GOLD);
      markNew(Rect{X - 4, Y, X + textWidth(FONT_BIG, s) + 8, Y + FONT_BIG.ascent + FONT_BIG.descent + 4});
    }
    for (int i = 0; i < PUFFS; i++) {
      Spark& p = puff[i];
      p.vy += 620 * dt;
      p.x += p.vx * dt;
      p.y += p.vy * dt;
      if (p.y > SCR_H) continue;
      Rect r = {(int)p.x, (int)p.y, (int)(p.x + p.life), (int)(p.y + p.life)};
      fillRect(fb, r, K_WHITE);
      markNew(r);
    }
    drawFlakes(dt, SCR_H);
    endFrame();
  }
  takeTap();
}

static void openMap() {
  const float R = 402;
  uint32_t start = millis();
  for (;;) {
    float t = (millis() - start) / (float)MAP_OPEN_MS, r = R * powf(t, 1.6f);
    if (t >= 1) break;
    for (int y = 0; y < SCR_H; y++) {
      float dy = y - CHIMNEY_Y, out = r * r - dy * dy, in = (r - 5) * (r - 5) - dy * dy;
      if (out <= 0) continue;
      int wo = (int)sqrtf(out), wi = r > 5 && in > 0 ? (int)sqrtf(in) : -1;
      int x0 = max(0, CHIMNEY_X - wo), x1 = min(SCR_W, CHIMNEY_X + wo + 1);
      for (int x = x0; x < x1; x++) {
        if (abs(x - CHIMNEY_X) <= wi) {
          int e = min(SCR_W, CHIMNEY_X + wi + 1);
          memcpy(fb + y * SCR_W + x, bg + y * SCR_W + x, (e - x) * 2);
          x = e - 1;
        } else {
          fb[y * SCR_W + x] = K_WHITE;
        }
      }
    }
    flushRect(Rect{0, 0, SCR_W, SCR_H});
  }
  showWhole(bg);
}

static void flyFrom(float x, float y) {
  enterX = x;
  enterY = y;
  enterAt = hintAt = millis();
}

static void showMap() {
  showWhole(bg);
  memset(cellText, 0, sizeof(cellText));
  hintAt = millis();
}

static void setFastTrip(bool on) {
  fastTrip = on;
  fastSeconds = 0;
  fastEndedAt = 0;
  flyFrom(santaX, santaY);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LCD_BL, OUTPUT);
  analogWrite(PIN_LCD_BL, 0);
  pinMode(PIN_LCD_CS, OUTPUT);
  digitalWrite(PIN_LCD_CS, HIGH);
  pinMode(PIN_LCD_DC, OUTPUT);
  digitalWrite(PIN_LCD_DC, HIGH);

  SDRAM.begin();
  uint16_t** images[] = {&scene, &mapImg, &bg, &fb, &shown};
  for (uint16_t** p : images) *p = (uint16_t*)allocBytes(SCR_W * SCR_H * 2);

  if (!spiBegin()) halt("SPI did not start");
  lcdBegin();
  touchBegin();
  randomSeed(micros());

  santa[FACE_CALM] = unpack(IMG_SANTA);
  santa[FACE_LAUGH] = withFace(santa[FACE_CALM], IMG_FACE_LAUGH);
  santa[FACE_WINK] = withFace(santa[FACE_CALM], IMG_FACE_WINK);
  santa[FACE_SMILE] = withFace(santa[FACE_CALM], IMG_FACE_SMILE);
  arm[0] = unpack(IMG_ARM_0);
  arm[1] = unpack(IMG_ARM_1);
  arm[2] = unpack(IMG_ARM_2);
  sleigh[0] = unpack(IMG_SLEIGH_0);
  sleigh[1] = unpack(IMG_SLEIGH_1);
  chimneyFront = unpack(IMG_CHIMNEY_FRONT);
  logoSprite = unpack(IMG_LOGO);
  renderScene();
  renderMap();
  placeStops();

  memcpy(fb, scene, SCR_W * SCR_H * 2);
  for (int i = 0; i < SCR_W * SCR_H; i++) shown[i] = ~fb[i];
  if (!readBoardClock()) askClock(scene);
  playIntro();

  clearLights();
  tickClock();
  Where w = whereIs(routeSeconds());
  updateLights(w);
  openMap();
  flyFrom(CHIMNEY_X, CHIMNEY_Y - 20);
  lastFrame = millis();

  Date t = toDate(clockMs / 1000);
  char line[96];
  snprintf(line, sizeof(line), "Santa Tracker ready. Local time: %d-%02d-%02d %02d:%02d:%02d", t.year, t.month, t.day,
           t.hour, t.minute, t.second);
  Serial.println(line);
}

void loop() {
  tickClock();
  pollTouch();
  if (takeTap()) {
    if (inside(CELL[2], downX, downY)) {
      askClock(bg);
      fastTrip = false;
      showMap();
    } else {
      setFastTrip(!fastTrip);
    }
    lastFrame = millis();
  }

  uint32_t now = millis();
  if (now - lastFrame < 16) return;
  float dt = min((now - lastFrame) / 1000.0f, 0.1f);
  lastFrame = now;

  if (fastTrip) {
    if (now - enterAt > SLEIGH_ENTER_MS) fastSeconds += (double)dt * TRIP_SECONDS / FAST_TRIP_SECONDS;
    if (fastSeconds >= TRIP_SECONDS) {
      if (!fastEndedAt) fastEndedAt = now;
      if (now - fastEndedAt > 8000) setFastTrip(false);
    }
  }
  double s = fastTrip ? fastSeconds : routeSeconds();
  Where w = whereIs(s);
  updateLights(w);

  beginFrame(bg);
  drawFlakes(dt, MAP_BOTTOM);
  drawSleigh(w, dt);
  drawHint();
  endFrame();
  updatePanel(w, s);
}
