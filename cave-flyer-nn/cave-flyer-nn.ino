/*
 * CAVE FLYER: NIGHT RUN
 * For the HERO board (Arduino Uno compatible) and the 30 Days Lost in Space kit.
 *
 * Raise and lower your hand over the light sensor to fly the ship.
 *
 *   PHONE SONG  Play the song on your phone and press the dial on its first
 *               beat. The cave scrolls at the song's tempo. Turn the dial
 *               while flying if the gates drift off the beat.
 *   AULD LANG SYNE  The buzzer plays the tune, faster each time around. Stay
 *               near the middle of the cave and the notes come out right.
 *               Drift away and they go sour.
 *   CO-PILOT    A small neural network flies the tune. It learns by copying
 *               you, a little on every frame of every run you fly, and it
 *               remembers what it learned when unplugged. To make it forget,
 *               hold the dial in while plugging in the board.
 *   CALIBRATE   Teach it your room's light again.
 *
 * Press the dial during a run to quit.
 *
 * LIBRARIES (Tools > Manage Libraries)
 *   U8g2    by oliver
 *   TM1637  by Avishay Orpaz
 *
 * WIRING
 *   OLED            VCC 5V    GND GND   SCL A5   SDA A4
 *   4-digit display VCC 5V    GND GND   CLK 6    DIO 5
 *   Rotary dial     + 5V      GND GND   CLK 2    DT 3    SW 4
 *   Buzzer          one leg to 10, the other to GND
 *   Light sensor    one leg to 5V, the other to A0
 *   10k resistor    from A0 to GND
 *   (No 10k? See HAVE_RESISTOR below.)
 *   Beat LEDs       long legs to 7, 8, 9 and 11. All four short legs together,
 *                   then one 220 ohm resistor to GND.
 *   Red crash LED   long leg to 12, short leg through its own 220 ohm
 *                   resistor to GND
 */

#include <Arduino.h>
#include <Wire.h>
#include <EEPROM.h>
#include <U8g2lib.h>
#include <TM1637Display.h>

// ---------------------------------------------------------------- settings

const float SONG_BPM = 130.0;       // tempo of the song on your phone
const byte TUNE_BPM[] = { 100, 120, 140 };  // tempo each time around the tune
const int NUDGE_MS = 20;            // how far one dial click shifts the cave
const byte SMOOTHING = 2;           // 1 = twitchy ship, 4 = sluggish ship

// No 10k resistor? Set this to false, leave the resistor out, and move the
// light sensor's 5V leg to GND.
const bool HAVE_RESISTOR = true;

// The cave for the phone song. Each entry is { bars, energy }.
// Energy 0 is wide and gentle, 3 is a tight zigzag. The section lengths are
// estimates, so adjust them to match what you hear. One bar is four beats.
struct Section { byte bars; byte energy; };
const Section SONG[] PROGMEM = {
  { 8, 0 },  { 8, 2 },  { 16, 1 }, { 8, 2 },  { 16, 3 },
  { 4, 1 },  { 16, 1 }, { 8, 2 },  { 8, 0 },  { 8, 2 },
  { 16, 3 }, { 16, 3 }, { 8, 1 },
};
const byte SECTIONS = sizeof(SONG) / sizeof(SONG[0]);

// ---------------------------------------------------------------- hardware

const byte ENC_CLK = 2;   // must be 2 and 3: the only interrupt pins
const byte ENC_DT = 3;
const byte ENC_SW = 4;
const byte SEG_DIO = 5;
const byte SEG_CLK = 6;
const byte BUZZER = 10;
const byte LIGHT = A0;
const byte BEAT_LEDS[] = { 7, 8, 9, 11 };   // only one is ever lit at a time
const byte CRASH_LED = 12;

// If the picture is shifted or has a stripe of noise down one side, your
// OLED uses the other common chip. Swap the comment marks on these lines.
U8G2_SH1106_128X64_NONAME_2_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
// U8G2_SSD1306_128X64_NONAME_2_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

TM1637Display digits(SEG_CLK, SEG_DIO);

// ---------------------------------------------------------------- the tune

// "Auld Lang Syne" (traditional), one entry per eighth note.
// Numbers are MIDI notes (60 is middle C). H holds the last note, R is a rest.
const byte H = 1;
const byte R = 0;
const byte TUNE[] PROGMEM = {
  60, H,
  65, H, H, 65,  65, H, 69, H,
  67, H, H, 65,  67, H, 69, H,
  65, H, H, 65,  69, H, 72, H,
  74, H, H, H,   H,  H, 74, H,
  72, H, H, 69,  69, H, 65, H,
  67, H, H, 65,  67, H, 69, H,
  65, H, H, 62,  62, H, 60, H,
  65, H, H, H,   H,  H, 74, H,

  72, H, H, 69,  69, H, 65, H,
  67, H, H, 65,  67, H, 74, H,
  72, H, H, 69,  69, H, 72, H,
  74, H, H, H,   H,  H, 74, H,
  72, H, H, 69,  69, H, 65, H,
  67, H, H, 65,  67, H, 69, H,
  65, H, H, 62,  62, H, 60, H,
  65, H, H, H,   H,  H,
};
const int TUNE_LEN = sizeof(TUNE);
const byte TUNE_LOOPS = sizeof(TUNE_BPM);   // the cave narrows on each loop

// Frequencies of the octave from middle C, for turning notes into tones.
const unsigned int OCTAVE[] PROGMEM = {
  262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494
};

// ---------------------------------------------------------------- game state

enum Mode { PHONE_SONG, BUZZER_TUNE, COPILOT, CALIBRATE, MODE_COUNT };
Mode mode = PHONE_SONG;

const byte SHIP_X = 24;             // screen column of the ship's nose
const int UNITS_PER_PX = 8;         // 256 units is one beat, so 32 px a beat
const byte WINDOW = 6;              // beats visible at once, plus spares

int lightHigh = 800;                // sensor reading with your hand away
int lightLow = 200;                 // sensor reading with your hand low
int shipY16 = 32 * 16;              // ship height in sixteenths of a pixel

const unsigned char SHIP[] PROGMEM = { 0x03, 0x0E, 0x7F, 0x0E, 0x03 };

// ---------------------------------------------------------------- dial

volatile int encoderSteps = 0;

void encoderMoved() {
  static byte last = 3;
  static const int8_t TURN[16] = { 0, -1, 1, 0, 1, 0, 0, -1,
                                   -1, 0, 0, 1, 0, 1, -1, 0 };
  byte now = (digitalRead(ENC_CLK) << 1) | digitalRead(ENC_DT);
  encoderSteps += TURN[(last << 2) | now];
  last = now;
}

// Clicks turned since the last call. Positive is clockwise.
int dialClicks() {
  noInterrupts();
  int clicks = encoderSteps / 4;
  encoderSteps -= clicks * 4;
  interrupts();
  return clicks;
}

// True once, at the moment the dial is pushed in.
bool dialPressed() {
  static bool wasDown = false;
  static unsigned long changed = 0;
  bool down = digitalRead(ENC_SW) == LOW;
  if (down == wasDown || millis() - changed < 30) return false;
  changed = millis();
  wasDown = down;
  return down;
}

// ---------------------------------------------------------------- light sensor

// Averages over about 8 ms, which evens out the flicker of mains lighting.
int readLight() {
  long total = 0;
  for (byte i = 0; i < 16; i++) {
    total += analogRead(LIGHT);
    delayMicroseconds(400);
  }
  return total / 16;
}

int steadyLight() {
  long total = 0;
  for (byte i = 0; i < 32; i++) total += readLight();
  return total / 32;
}

void moveShip() {
  long y = map(readLight(), lightHigh, lightLow, 3 * 16, 60 * 16);
  y = constrain(y, 3 * 16, 60 * 16);
  shipY16 += ((int)y - shipY16) / SMOOTHING;
}

// ---------------------------------------------------------------- screens

void centered(const __FlashStringHelper *text, byte y) {
  char line[24];
  strncpy_P(line, (const char *)text, sizeof(line) - 1);
  line[sizeof(line) - 1] = 0;
  oled.drawStr((128 - oled.getStrWidth(line)) / 2, y, line);
}

void message(const __FlashStringHelper *a, const __FlashStringHelper *b,
             const __FlashStringHelper *c) {
  oled.firstPage();
  do {
    centered(a, 16);
    centered(b, 36);
    centered(c, 54);
  } while (oled.nextPage());
}

void waitForPress() {
  while (!dialPressed()) {}
}

void calibrate() {
  while (true) {
    message(F("LIGHT CHECK 1 of 2"), F("Move your hand away"), F("then press the dial"));
    waitForPress();
    lightHigh = steadyLight();
    tone(BUZZER, 880, 80);

    message(F("LIGHT CHECK 2 of 2"), F("Hand 1 inch above it"), F("then press the dial"));
    waitForPress();
    lightLow = steadyLight();
    tone(BUZZER, 1320, 80);

    if (abs(lightHigh - lightLow) >= 60) return;
    message(F("NOT ENOUGH SHADOW"), F("Put a lamp overhead"), F("Press to try again"));
    waitForPress();
  }
}

void chooseMode() {
  bool redraw = true;
  dialClicks();
  while (true) {
    int turn = dialClicks();
    if (turn) {
      mode = (Mode)((mode + (turn > 0 ? 1 : MODE_COUNT - 1)) % MODE_COUNT);
      tone(BUZZER, 660, 20);
      redraw = true;
    }
    if (redraw) {
      oled.firstPage();
      do {
        centered(F("CAVE FLYER"), 12);
        oled.drawHLine(20, 17, 88);
        centered(F("Phone song"), 29);
        centered(F("Auld Lang Syne"), 40);
        centered(F("Co-pilot"), 51);
        centered(F("Calibrate"), 62);
        oled.drawStr(8, 29 + 11 * mode, ">");
      } while (oled.nextPage());
      redraw = false;
    }
    if (dialPressed()) return;
  }
}

// ---------------------------------------------------------------- cave shape

// The same input always gives the same output, so the cave never changes.
byte scramble(unsigned int n) {
  n = n * 40503U + 12345U;
  n ^= n >> 7;
  n *= 30011U;
  return n >> 8;
}

int songBeats() {
  int bars = 0;
  for (byte i = 0; i < SECTIONS; i++) bars += pgm_read_byte(&SONG[i].bars);
  return bars * 4;
}

int runLength() {
  return mode == PHONE_SONG ? songBeats() : TUNE_LEN / 2 * TUNE_LOOPS;
}

byte energyAt(int beat) {
  if (beat < 0) return 0;
  if (mode != PHONE_SONG) return min(beat / (TUNE_LEN / 2) + 1, 3);
  int end = 0;
  for (byte i = 0; i < SECTIONS; i++) {
    end += pgm_read_byte(&SONG[i].bars) * 4;
    if (beat < end) return pgm_read_byte(&SONG[i].energy);
  }
  return 0;
}

byte gapAt(int beat) {
  static const byte GAP[] = { 42, 37, 33, 30 };
  return beat < 4 ? 44 : GAP[energyAt(beat)];
}

// Note sounding at an eighth-note step, looking back through holds and rests.
byte noteAt(int step) {
  step %= TUNE_LEN;
  while (step > 0 && pgm_read_byte(&TUNE[step]) <= H) step--;
  return pgm_read_byte(&TUNE[step]);
}

// Turning points of the phone-song cave: up, down, up, down, by varying amounts.
int turningPoint(int beat, byte spacing) {
  static const byte SWING[] = { 9, 11, 13, 13 };
  if (beat < 4) return 32;
  byte swing = SWING[energyAt(beat)];
  int amount = swing / 2 + scramble(beat) % (swing / 2 + 1);
  return ((beat / spacing) & 1) ? 31 + amount : 31 - amount;
}

int centerAt(int beat) {
  if (beat < 0) return 32;
  if (mode != PHONE_SONG) {
    int y = 32 - ((int)noteAt(beat * 2) - 67) * 2;   // higher note, higher cave
    return constrain(y, 20, 43);
  }
  static const byte SPACING[] = { 4, 4, 2, 2 };
  byte spacing = SPACING[energyAt(beat)];
  int start = beat - beat % spacing;
  // Each turning point uses its own section's spacing, so sections join up.
  int a = turningPoint(start, SPACING[energyAt(start)]);
  int b = turningPoint(start + spacing, SPACING[energyAt(start + spacing)]);
  return a + (b - a) * (beat - start) / spacing;
}

bool gateAt(int beat) {
  if (beat < 4 || beat >= runLength()) return false;
  byte energy = energyAt(beat);
  if (energy == 0) return beat % 4 == 0;
  if (energy < 3) return beat % 2 == 0;
  return beat % 4 != 3;
}

byte gateHalf(int beat) {
  return gapAt(beat) / 2 - 6;
}

// ---------------------------------------------------------------- drawing

int centers[WINDOW];
int gaps[WINDOW];
bool gates[WINDOW];
int firstBeat;

void loadWindow(long pos) {
  firstBeat = (int)((pos - (long)SHIP_X * UNITS_PER_PX + 256L * 4) / 256) - 4;
  for (byte i = 0; i < WINDOW; i++) {
    centers[i] = centerAt(firstBeat + i);
    gaps[i] = gapAt(firstBeat + i);
    gates[i] = gateAt(firstBeat + i);
  }
}

// Cave middle and half-height at a position. Must be inside the window.
void caveAt(long at, int &middle, int &half) {
  long offset = at - firstBeat * 256L;
  byte i = constrain(offset / 256, 0, WINDOW - 2);
  int part = offset - i * 256L;
  middle = centers[i] + (long)(centers[i + 1] - centers[i]) * part / 256;
  half = (gaps[i] + (long)(gaps[i + 1] - gaps[i]) * part / 256) / 2;
}

// Cave outline for each screen column, worked out once per frame.
byte colTop[128];
byte colBottom[128];
int leftEdge;                       // screen column 0, in pixels from the window start
unsigned int cityScroll;

void outlineCave(long pos) {
  int px = (pos - firstBeat * 256L) / UNITS_PER_PX - SHIP_X;
  leftEdge = px;
  cityScroll = (pos + 1024) / (UNITS_PER_PX * 4);
  for (byte x = 0; x < 128; x++, px++) {
    byte i = px / 32;
    int part = px % 32;
    int middle = centers[i] + (centers[i + 1] - centers[i]) * part / 32;
    int half = (gaps[i] + (gaps[i + 1] - gaps[i]) * part / 32) / 2;
    colTop[x] = max(middle - half, 1);
    colBottom[x] = min(middle + half, 62);
  }
}

// Bits for every row above y, within the strip of 8 rows starting at rowTop.
byte rowsAbove(int y, int rowTop) {
  static const byte FILL[] = { 0, 1, 3, 7, 15, 31, 63, 127, 255 };
  return FILL[constrain(y - rowTop, 0, 8)];
}

// Fills the part of the screen held in memory right now (16 rows of it).
void drawCave() {
  uint8_t *out = oled.getBufferPtr();
  byte firstStrip = oled.getBufferCurrTileRow();
  for (byte strip = firstStrip; strip < firstStrip + 2; strip++) {
    int rowTop = strip * 8;
    for (byte x = 0; x < 128; x++) {
      byte top = colTop[x], bottom = colBottom[x];
      byte ceiling = rowsAbove(top + 1, rowTop);
      byte ground = ~rowsAbove(bottom, rowTop);
      byte edges = (ceiling & ~rowsAbove(top - 1, rowTop)) |
                   (ground & rowsAbove(bottom + 2, rowTop));
      byte open = ~(ceiling | ground);
      byte pixels = edges | ((ceiling | ground) & ((x & 1) ? 0x11 : 0x44));

      byte px = leftEdge + x;       // gates are the first 2 pixels of a beat
      byte g = px / 32;
      if (open && px % 32 < 2 && gates[g]) {
        byte reach = gateHalf(firstBeat + g);
        pixels |= open & (rowsAbove(centers[g] - reach, rowTop) |
                          ~rowsAbove(centers[g] + reach + 1, rowTop));
      }

      // Lit windows in the buildings behind the cave.
      unsigned int cityX = x + cityScroll;
      if (open && cityX % 4 == 1 && cityX % 16 < 12 &&
          strip >= 2 + scramble(cityX / 16) % 5)
        pixels |= open & scramble(cityX * 8 + strip) & 0x22;

      *out++ = pixels;
    }
  }
}

void drawShip(bool visible) {
  if (!visible) return;
  int y = shipY16 / 16;
  oled.setDrawColor(0);
  oled.drawBox(SHIP_X - 9, y - 3, 10, 7);
  oled.setDrawColor(1);
  oled.drawXBMP(SHIP_X - 7, y - 2, 8, 5, SHIP);
}

// ---------------------------------------------------------------- sound

unsigned long effectUntil = 0;
unsigned int humming = 0;

void effect(unsigned int pitch, byte ms) {
  tone(BUZZER, pitch, ms);
  effectUntil = millis() + ms;
  humming = 0;
}

unsigned int pitchOf(int note) {
  note = constrain(note, 48, 95);
  unsigned int hz = pgm_read_word(&OCTAVE[note % 12]);
  if (note < 60) return hz / 2;
  return hz << (note / 12 - 5);
}

// Plays the tune, bent out of key by how far the ship is from the middle.
void playTune(long pos) {
  if (millis() < effectUntil) return;
  if (pos >= runLength() * 256L) return;
  int step = pos / 128;
  unsigned int want = 0;
  bool lastSliver = pos % 128 > 112;
  byte entry = pgm_read_byte(&TUNE[step % TUNE_LEN]);
  byte next = pgm_read_byte(&TUNE[(step + 1) % TUNE_LEN]);
  if (entry != R && !(lastSliver && next != H)) {
    int middle, half;
    caveAt(pos, middle, half);
    int off = middle - shipY16 / 16;
    int bend = abs(off) <= 7 ? 0 : (off > 0 ? (off - 4) / 3 : (off + 4) / 3);
    want = pitchOf(noteAt(step) + bend);
  }
  if (want == humming) return;
  humming = want;
  if (want) tone(BUZZER, want);
  else noTone(BUZZER);
}

// ---------------------------------------------------------------- co-pilot

// A neural network with 4 inputs, 6 hidden units and 1 output. The inputs are
// the middle of the cave half a beat ago, now, half a beat ahead and one beat
// ahead. The output is the height you would fly at.
//
// It is not shown the ship's own height. If it were, it could score well in
// training by answering "stay where you are" and never learn to steer.
const byte INPUTS = 4;
const byte HIDDEN = 6;
const float LEARNING_RATE = 0.03;
const byte SAVED = 0xA7;            // marks the EEPROM as holding a network

struct Network {
  float in[HIDDEN][INPUTS + 1];     // the last weight in each row is the bias
  float out[HIDDEN + 1];
} net;

float inputs[INPUTS];
float hidden[HIDDEN];
float averageMiss;                  // pixels between its guess and your ship

void forgetEverything() {
  float *w = (float *)&net;
  for (byte i = 0; i < sizeof(net) / sizeof(float); i++)
    w[i] = ((int)scramble(i * 7 + 50) - 128) / 256.0;
}

void loadNetwork() {
  if (EEPROM.read(0) == SAVED) EEPROM.get(1, net);
  else forgetEverything();
}

void saveNetwork() {
  EEPROM.put(1, net);
  EEPROM.update(0, SAVED);
}

void lookAtCave(long pos) {
  for (byte i = 0; i < INPUTS; i++) {
    int middle, half;
    caveAt(pos + ((int)i - 1) * 128, middle, half);
    inputs[i] = (middle - 32) / 12.0;
  }
}

// Forward pass: the network's idea of the right ship height, scaled.
float think() {
  float answer = net.out[HIDDEN];
  for (byte h = 0; h < HIDDEN; h++) {
    float sum = net.in[h][INPUTS];
    for (byte i = 0; i < INPUTS; i++) sum += net.in[h][i] * inputs[i];
    hidden[h] = sum / (1 + fabs(sum));          // a cheap S-shaped curve
    answer += net.out[h] * hidden[h];
  }
  return answer;
}

// Backpropagation, one example at a time: nudge every weight so the network's
// answer lands a little closer to where you flew.
void learnFrom(int yourY16) {
  float error = think() - (yourY16 / 16.0 - 32) / 12.0;
  averageMiss += (fabs(error) * 12 - averageMiss) * 0.01;
  for (byte h = 0; h < HIDDEN; h++) {
    float slope = 1 - fabs(hidden[h]);
    float blame = error * net.out[h] * slope * slope;
    net.out[h] -= LEARNING_RATE * error * hidden[h];
    for (byte i = 0; i < INPUTS; i++)
      net.in[h][i] -= LEARNING_RATE * blame * inputs[i];
    net.in[h][INPUTS] -= LEARNING_RATE * blame;
  }
  net.out[HIDDEN] -= LEARNING_RATE * error;
}

// ---------------------------------------------------------------- lights

// Lights one beat LED, or none if given 255.
void beatLight(byte which) {
  for (byte i = 0; i < 4; i++) digitalWrite(BEAT_LEDS[i], LOW);
  if (which < 4) digitalWrite(BEAT_LEDS[which], HIGH);
}

// One LED per beat, or two per beat once the streak reaches 10.
void updateLights(long pos, int streak, bool crashed) {
  int unitsEach = streak >= 10 ? 128 : 256;
  // The tune starts on a pickup note, so its first full bar starts one beat in.
  if (mode != PHONE_SONG) pos += 256 * 3;
  bool lit = pos % unitsEach < unitsEach * 5L / 8;   // a gap makes it pulse
  beatLight(lit ? (pos / unitsEach) % 4 : 255);
  digitalWrite(CRASH_LED, crashed);
}

void lightsOff() {
  beatLight(255);
  digitalWrite(CRASH_LED, LOW);
}

// A quick back-and-forth sweep to finish a good run.
void celebrate() {
  for (byte i = 0; i < 24; i++) {
    byte step = i % 6;
    beatLight(step < 4 ? step : 6 - step);
    delay(60);
  }
  lightsOff();
}

// ---------------------------------------------------------------- a run

unsigned long started;
int nudge;

// How far into the run we are. 256 units is one beat.
long position() {
  long ms = millis() - started;
  if (mode == PHONE_SONG)
    return max((long)((ms + nudge) * (SONG_BPM * 256.0 / 60000.0)), 0L);
  const int loopBeats = TUNE_LEN / 2;
  long done = 0;
  for (byte i = 0; i < TUNE_LOOPS; i++) {
    long loopMs = loopBeats * 60000L / TUNE_BPM[i];
    if (ms < loopMs) return done + (long)(ms * (TUNE_BPM[i] * 256.0 / 60000.0));
    ms -= loopMs;
    done += loopBeats * 256L;
  }
  return done;
}

void showResults(int hits, int total, int best) {
  char gateLine[20], streakLine[20], missLine[20];
  snprintf_P(missLine, sizeof(missLine), PSTR("Co-pilot off %d px"), (int)(averageMiss + 0.5));
  snprintf_P(gateLine, sizeof(gateLine), PSTR("Gates %d of %d"), hits, total);
  snprintf_P(streakLine, sizeof(streakLine), PSTR("Best streak %d"), best);
  oled.firstPage();
  do {
    centered(F("RUN COMPLETE"), 12);
    oled.drawHLine(20, 17, 88);
    oled.drawStr(14, 32, gateLine);
    oled.drawStr(14, 46, streakLine);
    if (mode != COPILOT) oled.drawStr(14, 60, missLine);
  } while (oled.nextPage());
  digits.showNumberDec(best);
  if (best >= 10) celebrate();
  waitForPress();
}

void fly() {
  if (mode == PHONE_SONG)
    message(F("Get the song ready"), F("Press play, then hit"), F("the dial on beat one"));
  else if (mode == COPILOT)
    message(F("Hands off!"), F("Press the dial and"), F("watch it fly"));
  else
    message(F("Hold your hand about"), F("5 inches up, then"), F("press the dial"));
  waitForPress();

  started = millis();
  nudge = 0;
  const long finish = runLength() * 256L;
  int lastBeat = 0;
  int hits = 0, total = 0, streak = 0, best = 0;
  int shown = -1;
  unsigned long nudgeShownUntil = 0, safeUntil = 0;
  shipY16 = 32 * 16;
  averageMiss = 12;
  humming = 0;
  dialClicks();

  while (true) {
    int turn = dialClicks();
    if (turn && mode == PHONE_SONG) {
      nudge += turn * NUDGE_MS;
      digits.showNumberDec(nudge);
      nudgeShownUntil = millis() + 900;
      shown = -1;
    }

    if (mode != COPILOT) moveShip();
    unsigned long now = millis();
    long pos = position();
    if (pos >= finish || dialPressed()) break;
    loadWindow(pos);

    lookAtCave(pos);
    if (mode == COPILOT) shipY16 = constrain((think() * 12 + 32) * 16, 3 * 16, 60 * 16);
    else if (now > safeUntil) learnFrom(shipY16);   // no lessons from crashes

    int ship = shipY16 / 16;
    int middle, half;
    caveAt(pos, middle, half);

    // Hitting a wall costs the streak, then you get a moment to recover.
    if (abs(ship - middle) > half - 2 && now > safeUntil) {
      streak = 0;
      safeUntil = now + 700;
      effect(90, 120);
    }

    // Score each gate as its beat reaches the ship.
    int beat = pos / 256;
    while (lastBeat < beat) {
      lastBeat++;
      if (!gateAt(lastBeat)) continue;
      total++;
      if (abs(ship - centerAt(lastBeat)) <= gateHalf(lastBeat) - 1) {
        hits++;
        streak++;
        if (streak > best) best = streak;
        if (mode == PHONE_SONG) effect(1760, 20);
      } else {
        streak = 0;
        if (now > safeUntil) effect(140, 60);
      }
    }

    outlineCave(pos);
    bool shipVisible = now > safeUntil || (now / 80) % 2;
    oled.firstPage();
    do {
      drawCave();
      drawShip(shipVisible);
      // Sound and lights update several times a frame, to keep time.
      long at = position();
      if (mode != PHONE_SONG) playTune(at);
      updateLights(at, streak, millis() < safeUntil);
    } while (oled.nextPage());

    if (streak != shown && millis() > nudgeShownUntil) {
      digits.showNumberDec(streak);
      shown = streak;
    }
  }

  noTone(BUZZER);
  lightsOff();
  if (mode != COPILOT) saveNetwork();
  showResults(hits, total, best);
}

// ---------------------------------------------------------------- main

void setup() {
  pinMode(ENC_CLK, INPUT_PULLUP);
  pinMode(ENC_DT, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);
  pinMode(BUZZER, OUTPUT);
  for (byte i = 0; i < 4; i++) pinMode(BEAT_LEDS[i], OUTPUT);
  pinMode(CRASH_LED, OUTPUT);
  if (!HAVE_RESISTOR) pinMode(LIGHT, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(ENC_CLK), encoderMoved, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_DT), encoderMoved, CHANGE);

  oled.setBusClock(400000);
  oled.begin();
  oled.setFont(u8g2_font_6x10_tr);
  digits.setBrightness(4);
  digits.showNumberDec(0);

  loadNetwork();
  if (digitalRead(ENC_SW) == LOW) {
    forgetEverything();
    saveNetwork();
    message(F("CO-PILOT ERASED"), F("Let go, then"), F("press the dial"));
    while (digitalRead(ENC_SW) == LOW) {}
    delay(50);
    waitForPress();
  }

  calibrate();
}

void loop() {
  chooseMode();
  if (mode == CALIBRATE) {
    calibrate();
    mode = PHONE_SONG;
  } else {
    fly();
  }
}