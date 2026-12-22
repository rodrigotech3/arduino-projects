// Arcade Console by Rodrigo Tech
// SPDX-FileCopyrightText: 2026 Rodrigo Tech
// SPDX-License-Identifier: MIT

#include <Arduino_GFX_Library.h>
#include <SPI.h>
#include <Wire.h>
#include <SDRAM.h>

#define TFT_CS   10
#define TFT_DC    6
#define TFT_RST   7
#define TFT_BL    5
#define CTP_RST   4
#define CTP_INT   3
#define CTP_ADDR 0x38

#define TFT_ROTATION   2
#define TFT_IPS        false
#define TOUCH_SWAP_XY  false
#define TOUCH_FLIP_X   true
#define TOUCH_FLIP_Y   true
#define SPI_HZ         24000000

#define SCR_W     320
#define SCR_H     480
#define STEP_MS   16
#define TW        4
#define TH        8
#define TCOLS     (SCR_W / TW)
#define TROWS     (SCR_H / TH)
#define GAMES     2

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
const uint16_t C_BLACK = 0x0000;
const uint16_t C_WHITE = 0xFFFF;

class GigaSPI1Bus : public Arduino_DataBus {
public:
  GigaSPI1Bus(int8_t dc, int8_t cs) : _dc(dc), _cs(cs) {}

  bool begin(int32_t speed = GFX_NOT_DEFINED, int8_t dataMode = GFX_NOT_DEFINED) {
    _speed = (speed == GFX_NOT_DEFINED) ? 24000000 : speed;
    ::pinMode(_dc, OUTPUT);
    ::digitalWrite(_dc, HIGH);
    ::pinMode(_cs, OUTPUT);
    ::digitalWrite(_cs, HIGH);
    SPI1.begin();
    return true;
  }
  void beginWrite() {
    SPI1.beginTransaction(SPISettings(_speed, MSBFIRST, SPI_MODE0));
    ::digitalWrite(_dc, HIGH);
    ::digitalWrite(_cs, LOW);
  }
  void endWrite() {
    ::digitalWrite(_cs, HIGH);
    SPI1.endTransaction();
  }
  void writeCommand(uint8_t c) {
    ::digitalWrite(_dc, LOW);
    SPI1.transfer(c);
    ::digitalWrite(_dc, HIGH);
  }
  void writeCommand16(uint16_t c) {
    ::digitalWrite(_dc, LOW);
    _buf[0] = c >> 8;
    _buf[1] = c & 0xFF;
    SPI1.transfer(_buf, 2);
    ::digitalWrite(_dc, HIGH);
  }
  void writeCommandBytes(uint8_t* data, uint32_t len) {
    ::digitalWrite(_dc, LOW);
    sendBytes(data, len);
    ::digitalWrite(_dc, HIGH);
  }
  void write(uint8_t d) {
    SPI1.transfer(d);
  }
  void write16(uint16_t d) {
    _buf[0] = d >> 8;
    _buf[1] = d & 0xFF;
    SPI1.transfer(_buf, 2);
  }
  void writeRepeat(uint16_t p, uint32_t len) {
    while (len) {
      uint32_t n = len > BUF_PIX ? BUF_PIX : len;
      for (uint32_t i = 0; i < n; i++) {
        _buf[i * 2] = p >> 8;
        _buf[i * 2 + 1] = p & 0xFF;
      }
      SPI1.transfer(_buf, n * 2);
      len -= n;
    }
  }
  void writePixels(uint16_t* data, uint32_t len) {
    while (len) {
      uint32_t n = len > BUF_PIX ? BUF_PIX : len;
      for (uint32_t i = 0; i < n; i++) {
        _buf[i * 2] = data[i] >> 8;
        _buf[i * 2 + 1] = data[i] & 0xFF;
      }
      SPI1.transfer(_buf, n * 2);
      data += n;
      len -= n;
    }
  }
  void writeBytes(uint8_t* data, uint32_t len) {
    sendBytes(data, len);
  }
  void writeIndexedPixels(uint8_t* data, uint16_t* idx, uint32_t len) {
    while (len--) write16(idx[*data++]);
  }
  void writeIndexedPixelsDouble(uint8_t* data, uint16_t* idx, uint32_t len) {
    while (len--) {
      uint16_t p = idx[*data++];
      write16(p);
      write16(p);
    }
  }

private:
  static const uint32_t BUF_PIX = 512;
  int8_t _dc, _cs;
  int32_t _speed = 24000000;
  uint8_t _buf[BUF_PIX * 2];

  void sendBytes(uint8_t* data, uint32_t len) {
    while (len) {
      uint32_t n = len > sizeof(_buf) ? sizeof(_buf) : len;
      memcpy(_buf, data, n);
      SPI1.transfer(_buf, n);
      data += n;
      len -= n;
    }
  }
};

GigaSPI1Bus* bus = new GigaSPI1Bus(TFT_DC, TFT_CS);
Arduino_TFT* tft = new Arduino_ST7796(bus, TFT_RST, TFT_ROTATION, TFT_IPS);

class FrameCanvas : public Arduino_GFX {
public:
  uint16_t* buf = nullptr;
  FrameCanvas() : Arduino_GFX(SCR_W, SCR_H) {}
  bool begin(int32_t speed = GFX_NOT_DEFINED) override { return true; }
  void writePixelPreclipped(int16_t x, int16_t y, uint16_t c) override {
    buf[(int32_t)y * SCR_W + x] = c;
  }
  void writeFillRectPreclipped(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
    for (int16_t j = 0; j < h; j++) {
      uint16_t* p = buf + (int32_t)(y + j) * SCR_W + x;
      for (int16_t i = 0; i < w; i++) p[i] = c;
    }
  }
};

FrameCanvas canvas;
uint16_t* scrBuf = nullptr;
uint16_t* bgBuf = nullptr;
uint16_t* savedBuf = nullptr;

void fillR(int x, int y, int w, int h, uint16_t c) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > SCR_W) w = SCR_W - x;
  if (y + h > SCR_H) h = SCR_H - y;
  if (w <= 0 || h <= 0) return;
  for (int j = 0; j < h; j++) {
    uint16_t* p = canvas.buf + (y + j) * SCR_W + x;
    for (int i = 0; i < w; i++) p[i] = c;
  }
}

uint16_t darken(uint16_t c) { return (c >> 1) & 0x7BEF; }

uint16_t mix(uint16_t a, uint16_t b, int t) {
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
  int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  int r = ar + (br - ar) * t / 256;
  int g = ag + (bg - ag) * t / 256;
  int bl = ab + (bb - ab) * t / 256;
  return (r << 11) | (g << 5) | bl;
}

void gradient(int y0, int y1, uint16_t c0, uint16_t c1) {
  for (int y = y0; y < y1; y++) fillR(0, y, SCR_W, 1, mix(c0, c1, (y - y0) * 256 / (y1 - y0)));
}

void text(int x, int y, const char* s, int sz, uint16_t c) {
  canvas.setTextSize(sz);
  canvas.setTextColor(c);
  canvas.setCursor(x, y);
  canvas.print(s);
}
int textW(const char* s, int sz) { return strlen(s) * 6 * sz; }
void textC(int cx, int y, const char* s, int sz, uint16_t c) { text(cx - textW(s, sz) / 2, y, s, sz, c); }
void textCO(int cx, int y, const char* s, int sz, uint16_t c, uint16_t o) {
  int x = cx - textW(s, sz) / 2;
  for (int dx = -2; dx <= 2; dx += 2)
    for (int dy = -2; dy <= 2; dy += 2)
      if (dx || dy) text(x + dx, y + dy, s, sz, o);
  text(x, y, s, sz, c);
}

bool hit(int px, int py, int x, int y, int w, int h) {
  return px >= x && px < x + w && py >= y && py < y + h;
}

void bgBegin() { savedBuf = canvas.buf; canvas.buf = bgBuf; }
void bgEnd() { canvas.buf = savedBuf; }

struct Span { int16_t x0, x1, y0, y1; };

void pushRect(int tx0, int tx1, int ty0, int ty1) {
  int x = tx0 * TW, y = ty0 * TH;
  int w = (tx1 - tx0 + 1) * TW, h = (ty1 - ty0 + 1) * TH;
  tft->startWrite();
  tft->writeAddrWindow(x, y, w, h);
  for (int r = 0; r < h; r++) bus->writePixels(canvas.buf + (y + r) * SCR_W + x, w);
  tft->endWrite();
}

void present() {
  static Span open[TCOLS], next[TCOLS];
  static uint8_t dirty[TCOLS];
  int nOpen = 0;
  for (int ty = 0; ty < TROWS; ty++) {
    memset(dirty, 0, TCOLS);
    for (int r = 0; r < TH; r++) {
      int off = (ty * TH + r) * SCR_W;
      const uint32_t* a = (const uint32_t*)(canvas.buf + off);
      const uint32_t* b = (const uint32_t*)(scrBuf + off);
      for (int tx = 0; tx < TCOLS; tx++, a += 2, b += 2)
        if (a[0] != b[0] || a[1] != b[1]) dirty[tx] = 1;
    }
    int nNext = 0, tx = 0;
    while (tx < TCOLS) {
      if (!dirty[tx]) { tx++; continue; }
      int s = tx, e = tx;
      tx++;
      while (tx < TCOLS) {
        if (dirty[tx]) { e = tx; tx++; }
        else if (tx + 1 < TCOLS && dirty[tx + 1]) { e = tx + 1; tx += 2; }
        else break;
      }
      int y0 = ty;
      for (int i = 0; i < nOpen; i++) {
        if (open[i].x0 == s && open[i].x1 == e) { y0 = open[i].y0; open[i].x0 = -1; break; }
      }
      next[nNext++] = { (int16_t)s, (int16_t)e, (int16_t)y0, (int16_t)ty };
    }
    for (int i = 0; i < nOpen; i++)
      if (open[i].x0 >= 0) pushRect(open[i].x0, open[i].x1, open[i].y0, open[i].y1);
    memcpy(open, next, nNext * sizeof(Span));
    nOpen = nNext;
  }
  for (int i = 0; i < nOpen; i++) pushRect(open[i].x0, open[i].x1, open[i].y0, open[i].y1);
  uint16_t* t = scrBuf;
  scrBuf = canvas.buf;
  canvas.buf = t;
}

bool prevTouch = false;

struct Input { bool tDown, tHeld; int tx, ty; } in = {};

bool readTouch(int& x, int& y) {
  Wire.beginTransmission(CTP_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) return false;
  Wire.requestFrom(CTP_ADDR, 5);
  if (Wire.available() < 5) return false;
  uint8_t n = Wire.read() & 0x0F;
  uint8_t xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  if (n == 0 || n > 2) return false;
  x = ((xh & 0x0F) << 8) | xl;
  y = ((yh & 0x0F) << 8) | yl;
  if (TOUCH_SWAP_XY) { int t = x; x = y; y = t; }
  if (TOUCH_FLIP_X) x = SCR_W - 1 - x;
  if (TOUCH_FLIP_Y) y = SCR_H - 1 - y;
  return true;
}

void readInput() {
  int x, y;
  bool t = readTouch(x, y);
  if (t) { in.tx = x; in.ty = y; }
  if (t && !prevTouch) in.tDown = true;
  in.tHeld = t;
  prevTouch = t;
}

struct Part { float x, y, vx, vy; int life; uint16_t c; };
Part parts[100];

void clearParts() { for (auto& p : parts) p.life = 0; }

void boom(float x, float y, int n, uint16_t c1, uint16_t c2) {
  for (auto& p : parts) {
    if (n <= 0) break;
    if (p.life > 0) continue;
    float a = random(0, 628) / 100.0f;
    float s = random(10, 50) / 10.0f;
    p.x = x; p.y = y;
    p.vx = cosf(a) * s; p.vy = sinf(a) * s;
    p.life = random(20, 45);
    p.c = random(2) ? c1 : c2;
    n--;
  }
}

void updateParts() {
  for (auto& p : parts) {
    if (p.life <= 0) continue;
    p.x += p.vx; p.y += p.vy;
    p.vx *= 0.95f; p.vy *= 0.95f;
    p.life--;
  }
}

void drawParts() {
  for (auto& p : parts) {
    if (p.life <= 0) continue;
    int s = p.life > 25 ? 4 : (p.life > 10 ? 3 : 2);
    fillR((int)p.x - s / 2, (int)p.y - s / 2, s, s, p.c);
  }
}

enum Scene { SC_MENU, SC_FLAP, SC_UFO };
Scene scene = SC_MENU;
uint32_t stepCount = 0;
int best[GAMES] = { 0, 0 };
bool goOn = false, goNewBest = false;
uint32_t goStep = 0;
int goScore = 0;

void startScene(Scene s);

void showOver(int score) {
  goOn = true;
  goStep = stepCount;
  goScore = score;
  int i = scene - 1;
  goNewBest = score > best[i] && score > 0;
  if (score > best[i]) best[i] = score;
}

void drawBird(int x, int y, int frame) {
  canvas.fillTriangle(x - 10, y - 2, x - 21, y - 9, x - 20, y + 5, rgb(20, 60, 140));
  canvas.fillCircle(x, y, 14, rgb(20, 60, 140));
  canvas.fillCircle(x, y, 12, rgb(70, 150, 255));
  canvas.fillEllipse(x - 1, y + 5, 8, 5, rgb(245, 242, 225));
  int wy = frame == 0 ? y - 4 : (frame == 1 ? y + 1 : y + 5);
  canvas.fillEllipse(x - 5, wy, 7, 4, rgb(36, 96, 200));
  canvas.fillCircle(x + 5, y - 5, 4, C_WHITE);
  canvas.fillCircle(x + 6, y - 5, 2, C_BLACK);
  canvas.fillTriangle(x + 10, y - 2, x + 21, y + 1, x + 10, y + 4, rgb(255, 170, 40));
}

void drawUfo(int x, int y, uint16_t col, int ph) {
  canvas.fillEllipse(x, y - 5, 11, 9, rgb(140, 230, 255));
  canvas.fillEllipse(x - 4, y - 8, 3, 2, C_WHITE);
  canvas.fillEllipse(x, y + 2, 22, 7, darken(col));
  canvas.fillEllipse(x, y + 1, 20, 5, col);
  for (int i = -1; i <= 1; i++)
    canvas.fillCircle(x + i * 11, y + 3, 2, ((ph + i + 2) & 1) ? rgb(255, 255, 120) : C_WHITE);
}

void drawShip(int x, int y) {
  canvas.fillTriangle(x, y - 12, x - 22, y + 14, x + 22, y + 14, rgb(70, 90, 150));
  canvas.fillTriangle(x, y - 12, x - 18, y + 12, x + 18, y + 12, rgb(110, 140, 210));
  canvas.fillTriangle(x, y - 26, x - 9, y + 14, x + 9, y + 14, rgb(225, 230, 245));
  canvas.fillEllipse(x, y - 4, 4, 8, rgb(60, 200, 255));
  fillR(x - 23, y + 4, 3, 12, rgb(255, 70, 90));
  fillR(x + 20, y + 4, 3, 12, rgb(255, 70, 90));
  int fl = 8 + (stepCount % 4) * 3;
  canvas.fillTriangle(x - 6, y + 15, x + 6, y + 15, x, y + 15 + fl, rgb(255, 140, 30));
  canvas.fillTriangle(x - 3, y + 15, x + 3, y + 15, x, y + 15 + fl / 2, rgb(255, 240, 150));
}

void drawBack() {
  canvas.fillCircle(24, 24, 15, rgb(20, 22, 34));
  canvas.fillTriangle(17, 24, 28, 16, 28, 32, C_WHITE);
}

void drawOver() {
  char b[24];
  canvas.fillRoundRect(30, 140, 260, 250, 18, C_WHITE);
  canvas.fillRoundRect(34, 144, 252, 242, 15, rgb(24, 26, 46));
  textC(160, 162, "GAME OVER", 3, rgb(255, 96, 96));
  textC(160, 202, "SCORE", 2, rgb(170, 170, 200));
  snprintf(b, sizeof(b), "%d", goScore);
  textC(160, 224, b, 4, C_WHITE);
  snprintf(b, sizeof(b), "BEST %d", best[scene - 1]);
  textC(160, 266, b, 2, rgb(255, 214, 80));
  if (goNewBest && (stepCount / 15) % 2) textC(160, 290, "NEW BEST!", 2, rgb(120, 255, 140));
  canvas.fillRoundRect(46, 324, 108, 46, 12, rgb(70, 200, 110));
  textC(100, 339, "RETRY", 2, C_WHITE);
  canvas.fillRoundRect(166, 324, 108, 46, 12, rgb(80, 120, 230));
  textC(220, 339, "MENU", 2, C_WHITE);
}

int menuSel = 0;
const char* GAME_NAME[GAMES] = { "SKY HOP", "UFO STRIKE" };
const uint16_t CARD_BG[GAMES] = { rgb(70, 160, 230), rgb(18, 14, 44) };

int cardY(int i) { return 176 + i * 120; }

void menuStart() {
  bgBegin();
  gradient(0, SCR_H, rgb(18, 14, 46), rgb(70, 24, 80));
  for (int i = 0; i < 80; i++)
    fillR(random(SCR_W), random(SCR_H), 1 + random(2), 1, mix(rgb(110, 110, 160), C_WHITE, random(256)));
  bgEnd();
}

void menuUpdate() {
  if (in.tDown) {
    for (int i = 0; i < GAMES; i++) {
      if (hit(in.tx, in.ty, 16, cardY(i), 288, 96)) { menuSel = i; startScene((Scene)(i + 1)); return; }
    }
  }
}

void menuDraw() {
  char b[20];
  textCO(160, 34, "ARCADE", 6, rgb(255, 214, 60), rgb(140, 40, 20));
  textC(160, 96, "CHOOSE YOUR GAME", 2, rgb(200, 190, 240));
  for (int i = 0; i < GAMES; i++) {
    int y = cardY(i);
    bool s = (i == menuSel);
    int bw = s ? 4 : 2;
    uint16_t bc = s ? mix(rgb(255, 190, 30), rgb(255, 250, 190), (int)(128 + 120 * sinf(stepCount * 0.12f)))
                    : rgb(90, 80, 130);
    canvas.fillRoundRect(16, y, 288, 96, 16, bc);
    canvas.fillRoundRect(16 + bw, y + bw, 288 - bw * 2, 96 - bw * 2, 13, CARD_BG[i]);
    if (i == 0) drawBird(64, y + 48, s ? (stepCount / 5) % 3 : 1);
    if (i == 1) drawUfo(64, y + 46 + (s ? (int)(sinf(stepCount * 0.1f) * 3) : 0), rgb(255, 80, 200), stepCount / 8);
    text(114, y + 24, GAME_NAME[i], 3, C_WHITE);
    snprintf(b, sizeof(b), "BEST %d", best[i]);
    text(114, y + 62, b, 2, rgb(255, 230, 120));
  }
  textC(160, 456, "TAP A GAME TO PLAY", 1, rgb(170, 160, 210));
}

#define GROUND_Y 420
#define PW       58
#define CAP_H    22
#define GAP      150
#define SPACING  190
#define BIRD_X   90
const float GRAV = 0.38f, FLAP_V = -6.6f, MAX_FALL = 9.0f;

const uint16_t C_PB = rgb(236, 124, 70), C_PD = rgb(124, 52, 30), C_PL = rgb(255, 184, 130);
const uint16_t C_GRASS = rgb(96, 196, 72), C_GRASS_D = rgb(60, 150, 50);
const uint16_t C_DIRT1 = rgb(230, 206, 140), C_DIRT2 = rgb(212, 182, 112);

struct Pillar { float x; int gy; bool scored; };
struct FlapState { float y, vy, scroll; int state, score; uint32_t t0; Pillar p[3]; } flap;

void cloud(int x, int y, int s) {
  canvas.fillCircle(x, y, s, C_WHITE);
  canvas.fillCircle(x + s, y - s / 2, s * 5 / 4, C_WHITE);
  canvas.fillCircle(x + s * 5 / 2, y, s, C_WHITE);
  fillR(x, y, s * 5 / 2, s, C_WHITE);
}

void flapStart() {
  bgBegin();
  gradient(0, GROUND_Y, rgb(78, 168, 240), rgb(204, 238, 252));
  canvas.fillCircle(252, 96, 34, rgb(255, 236, 160));
  canvas.fillCircle(252, 96, 26, rgb(255, 248, 210));
  cloud(30, 120, 16);
  cloud(170, 70, 12);
  cloud(190, 200, 18);
  cloud(50, 280, 12);
  canvas.fillCircle(40, GROUND_Y + 40, 100, rgb(158, 216, 168));
  canvas.fillCircle(200, GROUND_Y + 60, 120, rgb(158, 216, 168));
  canvas.fillCircle(330, GROUND_Y + 30, 90, rgb(158, 216, 168));
  canvas.fillCircle(110, GROUND_Y + 40, 70, rgb(118, 192, 128));
  canvas.fillCircle(280, GROUND_Y + 50, 80, rgb(118, 192, 128));
  fillR(0, GROUND_Y, SCR_W, SCR_H - GROUND_Y, C_DIRT2);
  fillR(0, GROUND_Y, SCR_W, 6, C_GRASS);
  fillR(0, GROUND_Y + 6, SCR_W, 2, C_GRASS_D);
  for (int i = 0; i < 40; i++) fillR(random(SCR_W), random(GROUND_Y + 24, SCR_H), 3, 2, rgb(190, 160, 96));
  bgEnd();

  flap.y = 220; flap.vy = 0; flap.scroll = 0;
  flap.state = 0; flap.score = 0;
  for (int i = 0; i < 3; i++) {
    flap.p[i].x = SCR_W + 40 + i * SPACING;
    flap.p[i].gy = random(140, 291);
    flap.p[i].scored = false;
  }
}

void flapDie() {
  if (flap.state != 1) return;
  flap.state = 2;
  flap.t0 = stepCount;
  flap.vy = -3;
  boom(BIRD_X, flap.y, 16, C_WHITE, rgb(255, 170, 40));
}

void flapUpdate() {
  float speed = 2.6f + fminf(flap.score * 0.04f, 1.2f);
  bool tap = in.tDown;

  if (flap.state == 0) {
    flap.y = 220 + sinf(stepCount * 0.08f) * 8;
    flap.scroll += speed;
    if (tap) { flap.state = 1; flap.vy = FLAP_V; }
  } else if (flap.state == 1) {
    if (tap) flap.vy = FLAP_V;
    flap.vy += GRAV;
    if (flap.vy > MAX_FALL) flap.vy = MAX_FALL;
    flap.y += flap.vy;
    if (flap.y < 14) { flap.y = 14; flap.vy = 0; }
    flap.scroll += speed;
    for (auto& p : flap.p) {
      p.x -= speed;
      if (p.x < -PW - 10) { p.x += 3 * SPACING; p.gy = random(140, 291); p.scored = false; }
      if (!p.scored && p.x + PW < BIRD_X) { p.scored = true; flap.score++; }
      int top = p.gy - GAP / 2, bot = p.gy + GAP / 2;
      if (BIRD_X + 11 > p.x - 5 && BIRD_X - 11 < p.x + PW + 5 && (flap.y - 11 < top || flap.y + 11 > bot)) flapDie();
    }
    if (flap.y + 13 >= GROUND_Y) { flap.y = GROUND_Y - 13; flapDie(); }
  } else {
    flap.vy += GRAV;
    if (flap.vy > MAX_FALL) flap.vy = MAX_FALL;
    flap.y += flap.vy;
    if (flap.y > GROUND_Y - 13) flap.y = GROUND_Y - 13;
    if (!goOn && stepCount - flap.t0 > 45) showOver(flap.score);
  }
}

void pillarBody(int x, int y0, int y1) {
  int h = y1 - y0;
  if (h <= 0) return;
  fillR(x, y0, PW, h, C_PB);
  fillR(x, y0, 3, h, C_PD);
  fillR(x + 3, y0, 7, h, C_PL);
  fillR(x + PW - 3, y0, 3, h, C_PD);
}

void pillarCap(int x, int y) {
  fillR(x - 5, y, PW + 10, CAP_H, C_PD);
  fillR(x - 2, y + 3, PW + 4, CAP_H - 6, C_PB);
  fillR(x - 2, y + 3, 8, CAP_H - 6, C_PL);
}

void drawPillar(int x, int top, int bot) {
  pillarBody(x, 0, top - CAP_H);
  pillarCap(x, top - CAP_H);
  pillarBody(x, bot + CAP_H, GROUND_Y);
  pillarCap(x, bot);
}

void flapDraw() {
  char b[12];
  for (auto& p : flap.p) drawPillar((int)p.x, p.gy - GAP / 2, p.gy + GAP / 2);

  int s = (int)flap.scroll;
  for (int j = 0; j < 12; j++) {
    uint16_t* row = canvas.buf + (GROUND_Y + 8 + j) * SCR_W;
    for (int x = 0; x < SCR_W; x++) row[x] = (((x + j + s) % 24) < 12) ? C_DIRT1 : C_DIRT2;
  }

  int wing = flap.state == 2 ? 1 : (stepCount / 5) % 3;
  drawBird(BIRD_X, (int)flap.y, wing);

  if (flap.state == 0) {
    textCO(160, 130, "GET READY", 4, C_WHITE, rgb(30, 60, 110));
    textCO(160, 300, "TAP TO FLY", 2, C_WHITE, rgb(30, 60, 110));
  } else {
    snprintf(b, sizeof(b), "%d", flap.score);
    textCO(160, 50, b, 6, C_WHITE, rgb(40, 50, 70));
  }
}

#define SHIP_Y 422
const uint16_t UFO_COLS[4] = { rgb(255, 80, 200), rgb(120, 255, 90), rgb(255, 160, 40), rgb(80, 220, 255) };

struct Shot { bool on; float x, y; };
struct Ufo { bool on; float x, y, bx, ph, vy; uint16_t col; };
struct Star { float x, y, v; uint8_t sz; uint16_t c; };
struct SpaceState {
  float sx, tx;
  int lives, score, state, fireT, spawnT, inv;
  uint32_t t0, start;
  Shot b[24];
  Shot eb[16];
  Ufo u[12];
  Star st[60];
} space;

void nebula(int x, int y, int r, uint16_t c) {
  uint16_t base = rgb(10, 6, 26);
  canvas.fillCircle(x, y, r, mix(base, c, 90));
  canvas.fillCircle(x + r / 4, y - r / 5, r * 3 / 4, mix(base, c, 150));
  canvas.fillCircle(x - r / 6, y + r / 6, r / 2, mix(base, c, 210));
}

void planet(int cx, int cy, int r) {
  for (int y = -r; y <= r; y++) {
    for (int x = -r; x <= r; x++) {
      if (x * x + y * y > r * r) continue;
      int dx = x + r / 3, dy = y + r / 3;
      bool lit = dx * dx + dy * dy < r * r;
      uint16_t c = lit ? rgb(236, 146, 86) : rgb(120, 60, 48);
      if (((y + r) / 9) % 2 == 0) c = mix(c, C_BLACK, 40);
      int px = cx + x, py = cy + y;
      if (px >= 0 && px < SCR_W && py >= 0 && py < SCR_H) canvas.buf[py * SCR_W + px] = c;
    }
  }
}

void ufoStart() {
  bgBegin();
  gradient(0, SCR_H, rgb(4, 4, 18), rgb(16, 6, 34));
  nebula(80, 180, 90, rgb(120, 40, 170));
  nebula(250, 330, 80, rgb(30, 130, 150));
  for (int i = 0; i < 80; i++)
    fillR(random(SCR_W), random(SCR_H), 1, 1, mix(rgb(60, 60, 90), rgb(160, 160, 200), random(256)));
  planet(262, 110, 44);
  bgEnd();

  space.sx = space.tx = 160;
  space.lives = 3;
  space.score = 0;
  space.state = 0;
  space.fireT = 0;
  space.spawnT = 40;
  space.inv = 0;
  space.start = stepCount;
  for (auto& b : space.b) b.on = false;
  for (auto& e : space.eb) e.on = false;
  for (auto& u : space.u) u.on = false;
  for (int i = 0; i < 60; i++) {
    Star& s = space.st[i];
    int layer = i % 3;
    s.x = random(SCR_W);
    s.y = random(SCR_H);
    s.v = layer == 0 ? 0.6f : (layer == 1 ? 1.3f : 2.4f);
    s.sz = layer == 2 ? 2 : 1;
    s.c = layer == 0 ? rgb(120, 120, 150) : (layer == 1 ? rgb(190, 190, 220) : C_WHITE);
  }
}

void fireShot(float x) {
  for (auto& b : space.b) {
    if (b.on) continue;
    b.on = true; b.x = x; b.y = SHIP_Y - 26;
    return;
  }
}

void enemyShot(float x, float y) {
  for (auto& e : space.eb) {
    if (e.on) continue;
    e.on = true; e.x = x; e.y = y;
    return;
  }
}

void spawnUfo() {
  for (auto& u : space.u) {
    if (u.on) continue;
    u.on = true;
    u.bx = random(60, 261);
    u.y = -20;
    u.ph = random(0, 628) / 100.0f;
    u.vy = 0.7f + fminf(space.score / 400.0f, 1.2f);
    u.x = u.bx + sinf(u.ph) * 40;
    u.col = UFO_COLS[random(4)];
    return;
  }
}

void shipHit() {
  if (space.inv > 0 || space.state != 0) return;
  space.lives--;
  boom(space.sx, SHIP_Y, 30, rgb(255, 140, 30), rgb(255, 230, 80));
  if (space.lives <= 0) {
    space.state = 1;
    space.t0 = stepCount;
  } else {
    space.inv = 100;
  }
}

void ufoUpdate() {
  for (auto& s : space.st) {
    s.y += s.v;
    if (s.y > SCR_H) { s.y = 0; s.x = random(SCR_W); }
  }

  if (space.state == 0) {
    if (in.tHeld && in.ty > 60) space.tx = in.tx;
    space.tx = constrain(space.tx, 22, SCR_W - 22);
    space.sx += (space.tx - space.sx) * 0.3f;
    if (space.inv > 0) space.inv--;

    if (--space.fireT <= 0) {
      space.fireT = 11;
      if (space.score >= 300) { fireShot(space.sx - 10); fireShot(space.sx + 10); }
      else fireShot(space.sx);
    }
    if (--space.spawnT <= 0) {
      spawnUfo();
      int t = 75 - space.score / 15;
      space.spawnT = t < 22 ? 22 : t;
    }
  }

  for (auto& b : space.b) {
    if (!b.on) continue;
    b.y -= 10;
    if (b.y < -14) b.on = false;
  }
  for (auto& e : space.eb) {
    if (!e.on) continue;
    e.y += 4.2f;
    if (e.y > SCR_H + 6) e.on = false;
  }

  int fireChance = 3 + (space.score / 50 > 9 ? 9 : space.score / 50);
  for (auto& u : space.u) {
    if (!u.on) continue;
    u.ph += 0.04f;
    u.y += u.vy;
    u.x = u.bx + sinf(u.ph) * 40;
    if (u.y > SCR_H + 20) u.on = false;
    if (space.state == 0 && u.y > 0 && u.y < SHIP_Y - 60 && random(1000) < fireChance) enemyShot(u.x, u.y + 8);
  }

  for (auto& b : space.b) {
    if (!b.on) continue;
    for (auto& u : space.u) {
      if (!u.on) continue;
      if (fabsf(b.x - u.x) < 21 && fabsf(b.y - u.y) < 12) {
        b.on = false;
        u.on = false;
        boom(u.x, u.y, 18, u.col, C_WHITE);
        space.score += 10;
        break;
      }
    }
  }

  if (space.state == 0 && space.inv == 0) {
    for (auto& u : space.u) {
      if (!u.on) continue;
      if (fabsf(u.x - space.sx) < 30 && fabsf(u.y - SHIP_Y) < 24) {
        u.on = false;
        boom(u.x, u.y, 18, u.col, C_WHITE);
        shipHit();
      }
    }
    for (auto& e : space.eb) {
      if (!e.on) continue;
      if (fabsf(e.x - space.sx) < 14 && fabsf(e.y - SHIP_Y) < 18) {
        e.on = false;
        shipHit();
      }
    }
  }

  if (space.state == 1 && !goOn && stepCount - space.t0 > 70) showOver(space.score);
}

void ufoDraw() {
  char b[12];
  for (auto& s : space.st) fillR((int)s.x, (int)s.y, s.sz, s.sz, s.c);

  for (auto& e : space.eb) {
    if (!e.on) continue;
    canvas.fillCircle((int)e.x, (int)e.y, 4, rgb(255, 90, 40));
    canvas.fillCircle((int)e.x, (int)e.y, 2, rgb(255, 230, 120));
  }
  for (auto& sh : space.b) {
    if (!sh.on) continue;
    fillR((int)sh.x - 2, (int)sh.y, 4, 14, rgb(60, 220, 255));
    fillR((int)sh.x - 1, (int)sh.y + 1, 2, 12, C_WHITE);
  }
  for (auto& u : space.u)
    if (u.on) drawUfo((int)u.x, (int)u.y, u.col, stepCount / 8);

  if (space.state == 0 && (space.inv == 0 || (space.inv / 5) % 2 == 0)) drawShip((int)space.sx, SHIP_Y);

  snprintf(b, sizeof(b), "%d", space.score);
  textCO(160, 14, b, 3, C_WHITE, rgb(40, 20, 70));
  for (int i = 0; i < space.lives; i++) {
    int x = 300 - i * 22, y = 24;
    canvas.fillTriangle(x, y - 8, x - 7, y + 7, x + 7, y + 7, rgb(80, 220, 255));
  }

  if (stepCount - space.start < 70) textCO(160, 200, "GO!", 7, rgb(120, 255, 200), rgb(20, 60, 80));
}

void startScene(Scene s) {
  scene = s;
  goOn = false;
  clearParts();
  switch (s) {
    case SC_MENU: menuStart(); break;
    case SC_FLAP: flapStart(); break;
    case SC_UFO:  ufoStart();  break;
  }
}

void update() {
  stepCount++;

  if (scene != SC_MENU) {
    if (in.tDown && in.tx < 48 && in.ty < 48) { startScene(SC_MENU); return; }
    if (goOn) {
      if (stepCount - goStep > 30) {
        if (in.tDown && hit(in.tx, in.ty, 166, 324, 108, 46)) { startScene(SC_MENU); return; }
        if (in.tDown && hit(in.tx, in.ty, 46, 324, 108, 46)) { startScene(scene); return; }
      }
      in.tDown = false; in.tHeld = false;
    }
  }

  switch (scene) {
    case SC_MENU: menuUpdate(); break;
    case SC_FLAP: flapUpdate(); break;
    case SC_UFO:  ufoUpdate();  break;
  }
  updateParts();
}

void render() {
  memcpy(canvas.buf, bgBuf, SCR_W * SCR_H * 2);
  switch (scene) {
    case SC_MENU: menuDraw(); break;
    case SC_FLAP: flapDraw(); break;
    case SC_UFO:  ufoDraw();  break;
  }
  drawParts();
  if (scene != SC_MENU) drawBack();
  if (goOn) drawOver();
}

uint32_t lastT = 0, acc = 0;

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("1. Starting");

  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

  SDRAM.begin();
  Serial.println("2. SDRAM ready");
  const size_t FB_SIZE = SCR_W * SCR_H * 2;
  scrBuf = (uint16_t*)SDRAM.malloc(FB_SIZE);
  canvas.buf = (uint16_t*)SDRAM.malloc(FB_SIZE);
  bgBuf = (uint16_t*)SDRAM.malloc(FB_SIZE);
  if (!scrBuf || !canvas.buf || !bgBuf) {
    Serial.println("SDRAM allocation failed");
    while (true) delay(1000);
  }
  memset(scrBuf, 0, FB_SIZE);
  memset(canvas.buf, 0, FB_SIZE);
  memset(bgBuf, 0, FB_SIZE);
  canvas.setTextWrap(false);
  Serial.println("3. Buffers ready");

  tft->begin(SPI_HZ);
  tft->fillScreen(C_BLACK);
  Serial.println("4. Display ready");

  pinMode(CTP_RST, OUTPUT);
  digitalWrite(CTP_RST, LOW);
  delay(10);
  digitalWrite(CTP_RST, HIGH);
  delay(300);
  pinMode(CTP_INT, INPUT);
  Wire.begin();
  Wire.setClock(400000);

  Serial.println("5. Touch ready");

  randomSeed(micros());
  startScene(SC_MENU);
  lastT = millis();
  Serial.println("6. Menu running");
}

void loop() {
  readInput();

  uint32_t now = millis();
  acc += now - lastT;
  lastT = now;
  if (acc > 100) acc = 100;

  bool stepped = false;
  while (acc >= STEP_MS) {
    update();
    in.tDown = false;
    acc -= STEP_MS;
    stepped = true;
  }

  if (stepped) {
    render();
    present();
  }
}
