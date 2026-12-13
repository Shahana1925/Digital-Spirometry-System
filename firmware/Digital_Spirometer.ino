/*
  Digital Spirometer - ESP32 DevKit V1 (30-pin)
  Libraries (Library Manager): "Adafruit SSD1306", "Adafruit GFX Library"
  Board: "ESP32 Dev Module"

  PINS
    GPIO27  YF-S401 signal (through 10k/20k divider -> ~3.3 V)
    GPIO25  Buzzer driver (-> 1k resistor -> NPN base)
    GPIO26  Green LED (via 220 ohm)
    GPIO33  Red LED (via 220 ohm)
    GPIO14  Push button to GND (INPUT_PULLUP)
    GPIO19  Slide switch to GND (INPUT_PULLUP)
    GPIO21  OLED SDA, GPIO22 OLED SCL (OLED VCC = 3.3 V)
    GPIO34  MAX9814 OUT (optional)

  SWITCH: HIGH (open) = MEASURE mode, LOW (to GND) = CALIBRATE mode

  NOTE: This is a learning/prototype tool, not a certified medical device.
*/

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>
#include "esp_timer.h"   // esp_timer_get_time(): ISR-safe microsecond clock

// ---------- Pins ----------
const uint8_t PIN_FLOW  = 27;
const uint8_t PIN_BUZZ  = 25;
const uint8_t PIN_GREEN = 26;
const uint8_t PIN_RED   = 33;
const uint8_t PIN_BTN   = 14;
const uint8_t PIN_SW    = 19;
const uint8_t PIN_MIC   = 34;
const uint8_t PIN_SDA   = 21;
const uint8_t PIN_SCL   = 22;

// ---------- Settings you may need to change ----------
#define ENABLE_MIC 1         // set to 1 if MAX9814 is connected
const uint8_t OLED_ADDR = 0x3D; // most SSD1306 modules; some use 0x3D (check the back of the module)

// PLACEHOLDER ONLY. Commonly published figure for the YF-S401 is 5880 pulses
// per litre (98 Hz per L/min), but it is NOT verified for your unit.
// The OLED shows "UNCAL" until you run the calibration mode.
const float NOMINAL_PULSES_PER_LITER = 5880.0;

// Real volume (litres) you push through the sensor during calibration.
// Set it to YOUR measured volume. You can also type a number in the Serial Monitor.
float calVolumeL = 2.0;

const uint32_t WINDOW_MS         = 200;    // flow calculation window
const uint32_t START_TIMEOUT_MS  = 10000;  // give up if nobody blows
const uint32_t END_QUIET_MS      = 1000;   // no pulses this long = blow finished
const uint32_t MAX_TEST_MS       = 15000;  // safety limit
const uint16_t MIN_START_PULSES  = 3;      // noise gate to detect start (tunable)

// Cough/anomaly rule from the project framework: pulses in one 200 ms window.
// WARNING: by the datasheet range (~6 L/min max) a YF-S401 gives far fewer than
// 450 pulses per 200 ms, so this will never trigger. Watch "pulses_win" in the
// Serial Monitor during real blows and set a value that suits your sensor.
const uint32_t COUGH_PULSES_PER_WINDOW = 450;

// ---------- Globals ----------
Adafruit_SSD1306 display(128, 64, &Wire, -1);
bool oledOk = false;
Preferences prefs;

volatile uint32_t pulseCount = 0;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

float pulsesPerLiter = NOMINAL_PULSES_PER_LITER;
bool  calibrated = false;
float calTotalPulses = 0, calTotalL = 0;
uint16_t calRuns = 0;

enum Mode  { MODE_MEASURE, MODE_CALIB };
enum State { ST_IDLE, ST_WAIT, ST_RUN, ST_RESULT };
Mode  mode = MODE_MEASURE;
State state = ST_IDLE;

uint32_t stateStartMs = 0, blowStartMs = 0, lastActiveMs = 0, lastWinMs = 0;
uint32_t winBase = 0;
float peakLps = 0, fev1 = 0, volumeL = 0, durationS = 0, liveLps = 0;
bool fev1Done = false, cough = false, noFlow = false;
char resultLine[24] = "";

// ---------- Interrupt ----------
// Besides counting, the ISR records a microsecond timestamp for every 16th pulse
// (~2.7 mL at 5880 pulses/L). That gives a volume-versus-time curve with
// millisecond-level timing, independent of the 200 ms display windows and of OLED
// or Wi-Fi delays. Cost: 12 KB of RAM, a few extra instructions per pulse.
// ===== STAMPS BEGIN =====
#define STAMP_SHIFT 4
#define STAMP_STEP  (1UL << STAMP_SHIFT)     // pulses between timestamps
#define MAX_STAMPS  3072                     // 3072 x 16 pulses = ~8.4 L at 5880 pulses/L
volatile uint32_t stampUs[MAX_STAMPS];
volatile uint32_t firstPulseUs = 0;
volatile uint32_t lastPulseUs  = 0;

void IRAM_ATTR onPulse() {
  uint32_t now = (uint32_t)esp_timer_get_time();
  uint32_t c = pulseCount + 1;               // the ISR is the only writer while a test runs
  if (c == 1) firstPulseUs = now;
  if ((c & (STAMP_STEP - 1)) == 0) {
    uint32_t idx = (c >> STAMP_SHIFT) - 1;
    if (idx < MAX_STAMPS) stampUs[idx] = now;   // written BEFORE the count is published
  }
  lastPulseUs = now;
  pulseCount = c;
}
// ===== STAMPS END =====

uint32_t getPulses() {
  portENTER_CRITICAL(&mux);
  uint32_t p = pulseCount;
  portEXIT_CRITICAL(&mux);
  return p;
}
void clearPulses() {
  portENTER_CRITICAL(&mux);
  pulseCount = 0;
  portEXIT_CRITICAL(&mux);
}

// ---------- Helpers ----------
void leds(bool g, bool r) {
  digitalWrite(PIN_GREEN, g);
  digitalWrite(PIN_RED, r);
}

void beep(uint16_t ms) {
  digitalWrite(PIN_BUZZ, HIGH);
  delay(ms);
  digitalWrite(PIN_BUZZ, LOW);
}

volatile bool webPress = false;   // set by the web page Start/Stop button

bool buttonPressed() {
  if (webPress) { webPress = false; return true; }
  static bool last = HIGH;
  static uint32_t lastChange = 0;
  bool r = digitalRead(PIN_BTN);
  if (r != last && millis() - lastChange > 40) {
    lastChange = millis();
    last = r;
    if (r == LOW) return true;
  }
  return false;
}

void show(const char* l0, const char* l1, const char* l2, const char* l3) {
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);   display.print(l0);
  display.drawLine(0, 10, 127, 10, SSD1306_WHITE);
  display.setTextSize(2);
  display.setCursor(0, 15);  display.print(l1);
  display.setTextSize(1);
  display.setCursor(0, 38);  display.print(l2);
  display.setCursor(0, 52);  display.print(l3);
  display.display();
}

const char* header() {
  static char h[24];
  snprintf(h, sizeof(h), "%s %s", mode == MODE_MEASURE ? "MEASURE" : "CALIBRATE",
           calibrated ? "CAL-OK" : "UNCAL");
  return h;
}

void saveCal() {
  prefs.putBool("cal", calibrated);
  prefs.putFloat("ppl", pulsesPerLiter);
  prefs.putFloat("cp", calTotalPulses);
  prefs.putFloat("cl", calTotalL);
  prefs.putUShort("runs", calRuns);
}

void resetCal() {
  calibrated = false;
  pulsesPerLiter = NOMINAL_PULSES_PER_LITER;
  calTotalPulses = calTotalL = 0;
  calRuns = 0;
  saveCal();
  Serial.println("Calibration reset to placeholder value.");
}

void goIdle() {
  state = ST_IDLE;
  clearPulses();
}

// ---------- Serial commands ----------
void handleSerial() {
  if (!Serial.available()) return;
  String s = Serial.readStringUntil('\n');
  s.trim();
  if (s.length() == 0) return;
  if (s[0] == 'r' || s[0] == 'R') { resetCal(); return; }
  if (s[0] == 'h' || s[0] == 'H') {
    Serial.println("Commands: r = reset calibration, <number> = known volume in litres (e.g. 2.0)");
    return;
  }
  float v = s.toFloat();
  if (v > 0.1 && v < 10.0) {
    calVolumeL = v;
    Serial.printf("Known calibration volume set to %.3f L\n", calVolumeL);
  } else {
    Serial.println("Not understood. Type h for help.");
  }
}

// ---------- Explainable quality engine ----------
// After each blow the pulse timestamps are turned into a volume-time curve and checked
// against ATS/ERS-style acceptability ideas. Every failed check has a named reason with
// the measured number, so the OLED/web page can say WHY a test was rejected.
// Limits marked (heuristic) are NOT from the standard; tune them on your own device.
// ===== ENGINE BEGIN =====
#define QF_BEV     0x01   // start too slow / hesitant (back-extrapolated volume)
#define QF_DIP     0x02   // flow fell then recovered: cough, hesitation, second effort
#define QF_ABRUPT  0x04   // flow still high when it stopped
#define QF_SHORT   0x08   // no plateau and blow shorter than Q_FET_MIN_S
#define QF_SLOWPEF 0x10   // slow rise to peak flow (advice only)
#define QF_SAT     0x20   // peak flow above the sensor range you set (advice only)
#define QF_UNCAL   0x40   // not calibrated (advice only)
#define QF_TRUNC   0x80   // blow longer than the timestamp buffer (advice only)
#define Q_HARD_MASK (QF_BEV | QF_DIP | QF_ABRUPT | QF_SHORT)

const float Q_WIN_S       = 0.08f;   // flow-estimation window
const float Q_BEV_MIN_L   = 0.100f;  // back-extrapolated volume limit: 0.100 L or 5% of volume,
const float Q_BEV_FRAC    = 0.05f;   //   whichever is greater (ATS/ERS 2019)
const float Q_PLATEAU_L   = 0.025f;  // plateau: <= 25 mL in the last second (ATS/ERS)
const float Q_FET_MIN_S   = 6.0f;    // minimum blow time without a plateau (older ATS/ERS; adjustable)
const float Q_TPEF_MAX_S  = 0.12f;   // time-to-peak advice limit (clinic rule of thumb; a turbine's
                                     //   rotor inertia adds lag, so this only gives advice)
const float Q_DIP_DROP    = 0.25f;   // (heuristic) flow must fall >= 25% below the peak...
const float Q_DIP_RISE    = 0.20f;   // (heuristic) ...then rise >= 20% of peak to count as a dip
const float Q_ABRUPT_FRAC = 0.10f;   // (heuristic) stopped while still >= 10% of peak flow
const float SENSOR_MAX_LPM = 0.0f;   // set to your sensor/tube maximum in L/min; 0 = check off

struct Quality {
  bool    ok;
  uint8_t flags;
  char    grade;
  float   bevL, tpefS, fetS, tailL, endFrac, dipT;
};
Quality qual = { false, 0, '-', 0, 0, 0, 0, 0, -1 };

// point 0 = first pulse; point p>=1 = pulse number p*STAMP_STEP
static float qT(int p) {
  if (p <= 0) return 0.0f;
  return (float)((uint32_t)(stampUs[p - 1] - firstPulseUs)) * 1e-6f;
}
static float qV(int p) {
  if (p <= 0) return 0.0f;
  return ((float)((uint32_t)p * STAMP_STEP) - 1.0f) / pulsesPerLiter;
}
static float qVolAt(float t, int M) {        // volume (L) at time t, linear between stamps
  if (t <= 0.0f) return 0.0f;
  if (t >= qT(M)) return qV(M);
  int lo = 0, hi = M;
  while (hi - lo > 1) {
    int mid = (lo + hi) / 2;
    if (qT(mid) <= t) lo = mid; else hi = mid;
  }
  float ta = qT(lo), tb = qT(hi);
  if (tb <= ta) return qV(lo);
  return qV(lo) + (qV(hi) - qV(lo)) * (t - ta) / (tb - ta);
}

void analyzeBlow(uint32_t total) {
  Quality q = { false, 0, '-', 0, 0, 0, 0, 0, -1 };
  int M = (int)(total >> STAMP_SHIFT);
  bool trunc = false;
  if (M > MAX_STAMPS) { M = MAX_STAMPS; trunc = true; }
  if (M < 8 || pulsesPerLiter <= 0) { qual = q; return; }   // too little data to judge

  // Pass 1: sliding-window flow -> peak flow, and a dip-and-recover detector
  float pk = 0, runMin = 0, dipRaw = -1;
  int kPk = 0, jPk = 0, j = 1;
  for (int k = 0; k < M; k++) {
    if (j <= k) j = k + 1;
    float tk = qT(k);
    while (j <= M && qT(j) - tk < Q_WIN_S) j++;
    if (j > M) break;
    float f  = (qV(j) - qV(k)) / (qT(j) - tk);
    float tm = 0.5f * (tk + qT(j));
    if (pk > 0 && dipRaw < 0 && runMin <= pk * (1.0f - Q_DIP_DROP) && f >= runMin + Q_DIP_RISE * pk) dipRaw = tm;
    if (f > pk && dipRaw < 0) { pk = f; kPk = k; jPk = j; runMin = f; }   // after a dip, a later surge no longer redefines the start
    else if (f < runMin) runMin = f;
  }
  if (pk <= 0) { qual = q; return; }

  // Time zero: extend the steepest part of the curve back to zero volume
  float t0 = qT(kPk) - qV(kPk) / pk;
  float bev = 0;
  if (t0 > 0) bev = qVolAt(t0, M); else t0 = 0;
  float tpef = 0.5f * (qT(kPk) + qT(jPk)) - t0;
  if (tpef < 0) tpef = 0;

  float tEnd = qT(M);
  float fet  = tEnd - t0;
  float tail = qV(M) - qVolAt(tEnd - 1.0f, M);       // volume in the last second BEFORE the sensor went quiet
  float endFlow = (qV(M) - qVolAt(tEnd - Q_WIN_S, M)) / Q_WIN_S;
  float endFrac = endFlow / pk;

  uint8_t fl = 0;
  if (bev > fmaxf(Q_BEV_MIN_L, Q_BEV_FRAC * volumeL)) fl |= QF_BEV;
  if (dipRaw >= 0 || cough)                           fl |= QF_DIP;
  if (endFrac > Q_ABRUPT_FRAC)                        fl |= QF_ABRUPT;
  if (tail > Q_PLATEAU_L && fet < Q_FET_MIN_S)        fl |= QF_SHORT;
  if (tpef > Q_TPEF_MAX_S)                            fl |= QF_SLOWPEF;
  if (SENSOR_MAX_LPM > 0 && pk * 60.0f > SENSOR_MAX_LPM) fl |= QF_SAT;
  if (!calibrated)                                    fl |= QF_UNCAL;
  if (trunc)                                          fl |= QF_TRUNC;

  // The normal end rule is "1 s without pulses", which would pass any plateau test automatically.
  // So the plateau is judged on the last second before that silence: if flow was still delivering
  // more than 25 mL there, the sensor probably lost the tail (rotor start threshold) or the blow was cut short.
  int hard = __builtin_popcount(fl & Q_HARD_MASK);
  int soft = __builtin_popcount(fl & (uint8_t)~Q_HARD_MASK);
  q.ok = true; q.flags = fl;
  q.grade = hard >= 2 ? 'D' : hard == 1 ? 'C' : soft > 0 ? 'B' : 'A';
  q.bevL = bev; q.tpefS = tpef; q.fetS = fet; q.tailL = tail; q.endFrac = endFrac;
  q.dipT = dipRaw >= 0 ? fmaxf(0.0f, dipRaw - t0) : -1.0f;
  qual = q;

  Serial.printf("QUALITY: grade=%c flags=0x%02X bev=%.3f L tpef=%.0f ms fet=%.1f s tail=%.3f L endflow=%.0f%% dip=%.2f s\n",
                q.grade, fl, bev, tpef * 1000.0f, fet, tail, endFrac * 100.0f, q.dipT);
}

const char* qualMsg(uint8_t f) {             // shortest reason, highest priority first (fits the OLED)
  if (f & QF_BEV)     return "Start faster";
  if (f & QF_DIP)     return "Cough/dip?";
  if (f & QF_ABRUPT)  return "Ended abruptly";
  if (f & QF_SHORT)   return "Blow longer";
  if (f & QF_SLOWPEF) return "Blast harder";
  if (f & QF_SAT)     return "Over sensor range";
  if (f & QF_TRUNC)   return "Blow trimmed";
  if (f & QF_UNCAL)   return "Not calibrated";
  return "Good test";
}
// ===== ENGINE END =====

// ---------- Measure mode ----------
void measureLoop(bool pressed, uint32_t now) {
  char b1[24], b2[24], b3[24];

  switch (state) {
    case ST_IDLE:
      leds(true, false);
      show(header(), "READY", "Press button, then", "blow steadily");
      if (pressed) {
        clearPulses();
        stateStartMs = now;
        state = ST_WAIT;
        Serial.println("--- Test started: blow now ---");
      }
      break;

    case ST_WAIT: {
      leds((now / 250) % 2, false);  // blinking green
      show(header(), "BLOW NOW", "Waiting for flow...", "");
      if (pressed) { goIdle(); Serial.println("Test cancelled"); break; }
      uint32_t p = getPulses();
      if (p >= MIN_START_PULSES) {
        blowStartMs = lastActiveMs = lastWinMs = now;
        winBase = p;
        peakLps = 0; fev1 = 0; fev1Done = false; cough = false; noFlow = false; qual.ok = false;
        state = ST_RUN;
        Serial.println("t_ms,pulses_win,flow_Lmin,vol_L");
      } else if (now - stateStartMs > START_TIMEOUT_MS) {
        noFlow = true; volumeL = 0; qual.ok = false;
        strcpy(resultLine, "No flow - retry");
        state = ST_RESULT;
        leds(false, true);
        beep(150); delay(100); beep(150);
      }
      break;
    }

    case ST_RUN: {
      leds(true, false);
      uint32_t p = getPulses();
      if (!fev1Done && now - blowStartMs >= 1000) {
        fev1 = p / pulsesPerLiter;
        fev1Done = true;
      }
      if (now - lastWinMs >= WINDOW_MS) {
        uint32_t wp = p - winBase;
        float dt = (now - lastWinMs) / 1000.0f;
        liveLps = (wp / dt) / pulsesPerLiter;
        if (liveLps > peakLps) peakLps = liveLps;
        if (wp >= COUGH_PULSES_PER_WINDOW) cough = true;
        if (wp > 0) lastActiveMs = now;
        Serial.printf("%lu,%lu,%.2f,%.3f\n", (unsigned long)(now - blowStartMs),
                      (unsigned long)wp, liveLps * 60.0f, p / pulsesPerLiter);
        winBase = p;
        lastWinMs = now;
        snprintf(b1, sizeof(b1), "%.2f L", p / pulsesPerLiter);
        snprintf(b2, sizeof(b2), "Flow %.1f L/min", liveLps * 60.0f);
        show(header(), b1, b2, "Keep blowing...");
      }
      if (now - lastActiveMs >= END_QUIET_MS || now - blowStartMs >= MAX_TEST_MS || pressed) {
        uint32_t total = getPulses();
        volumeL = total / pulsesPerLiter;
        durationS = (lastActiveMs - blowStartMs) / 1000.0f;
        if (!fev1Done) fev1 = volumeL;
        analyzeBlow(total);
        bool bad = qual.ok ? ((qual.flags & Q_HARD_MASK) != 0) : cough;
        if (qual.ok) snprintf(resultLine, sizeof(resultLine), "%c: %s", qual.grade, qualMsg(qual.flags));
        else strcpy(resultLine, cough ? "COUGH? press=retry" : "OK press=again");
        Serial.printf("RESULT: volume=%.3f L, peak=%.2f L/s, vol@1s=%.3f L, time=%.1f s, %s\n",
                      volumeL, peakLps, fev1, durationS,
                      bad ? "ANOMALY" : "valid");
        if (!calibrated) Serial.println("WARNING: not calibrated - numbers are only approximate.");
        state = ST_RESULT;
        if (bad)   { leds(false, true); beep(120); delay(100); beep(120); delay(100); beep(120); }
        else       { leds(true, false); beep(400); }
      }
      break;
    }

    case ST_RESULT:
      if (noFlow) {
        show(header(), "NO FLOW", "Check tube/sensor", resultLine);
      } else {
        snprintf(b1, sizeof(b1), "%.2f L", volumeL);
        snprintf(b2, sizeof(b2), "PEF%.1fL/s 1s:%.2fL", peakLps, fev1);
        show(header(), b1, b2, resultLine);
      }
      if (pressed) goIdle();
      break;
  }
}

// ---------- Calibrate mode ----------
void calibLoop(bool pressed, uint32_t now) {
  char b1[24], b2[24], b3[24];

  switch (state) {
    case ST_IDLE:
      leds(true, false);
      snprintf(b1, sizeof(b1), "Vol %.2f L", calVolumeL);
      snprintf(b2, sizeof(b2), "Pulses/L %.0f", pulsesPerLiter);
      show(header(), b1, b2, "Button=start count");
      if (pressed) {
        clearPulses();
        state = ST_RUN;
        Serial.printf("Calibration run started. Pass exactly %.3f L through the sensor,\n"
                      "then press the button again.\n", calVolumeL);
      }
      break;

    case ST_RUN: {
      leds((now / 250) % 2, false);
      uint32_t p = getPulses();
      snprintf(b1, sizeof(b1), "%lu", (unsigned long)p);
      show(header(), b1, "pulses counted", "Button=stop");
      if (pressed) {
        if (p < 20) {
          Serial.println("Too few pulses - run discarded. Check wiring and flow direction.");
          strcpy(resultLine, "Too few pulses");
          leds(false, true); beep(150); delay(100); beep(150);
        } else {
          calTotalPulses += p;
          calTotalL += calVolumeL;
          calRuns++;
          pulsesPerLiter = calTotalPulses / calTotalL;
          calibrated = true;
          saveCal();
          Serial.printf("Run %u: %lu pulses / %.3f L = %.1f pulses/L (this run)\n"
                        "Average of all runs saved: %.1f pulses/L\n",
                        calRuns, (unsigned long)p, calVolumeL, p / calVolumeL, pulsesPerLiter);
          Serial.println("Repeat 3-5 times; runs should agree closely. Type r to reset.");
          snprintf(resultLine, sizeof(resultLine), "Saved. Runs: %u", calRuns);
          leds(true, false); beep(300);
        }
        state = ST_RESULT;
        stateStartMs = now;
      }
      break;
    }

    case ST_RESULT:
      snprintf(b1, sizeof(b1), "%.0f /L", pulsesPerLiter);
      show(header(), b1, resultLine, "Button=next run");
      if (pressed) goIdle();
      break;

    default:
      goIdle();
  }
}

#include "web.h"   // live web page (edit Wi-Fi name/password inside web.h)

// ---------- Setup / loop ----------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nDigital Spirometer starting...");

  pinMode(PIN_BUZZ, OUTPUT);  digitalWrite(PIN_BUZZ, LOW);
  pinMode(PIN_GREEN, OUTPUT); pinMode(PIN_RED, OUTPUT);
  leds(false, false);
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_SW, INPUT_PULLUP);
  pinMode(PIN_FLOW, INPUT);  // the 20k divider resistor holds it LOW when idle
  attachInterrupt(digitalPinToInterrupt(PIN_FLOW), onPulse, RISING);

#if ENABLE_MIC
  analogReadResolution(12);
#endif

  Wire.begin(PIN_SDA, PIN_SCL);
  oledOk = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledOk) Serial.println("OLED not found (check wiring / address 0x3C vs 0x3D). Continuing without it.");

  prefs.begin("spiro", false);
  calibrated     = prefs.getBool("cal", false);
  pulsesPerLiter = prefs.getFloat("ppl", NOMINAL_PULSES_PER_LITER);
  calTotalPulses = prefs.getFloat("cp", 0);
  calTotalL      = prefs.getFloat("cl", 0);
  calRuns        = prefs.getUShort("runs", 0);
  Serial.printf("Pulses per litre: %.1f (%s)\n", pulsesPerLiter,
                calibrated ? "calibrated" : "PLACEHOLDER - run calibration");

  // Startup self-test
  leds(true, true); beep(100); delay(200); leds(false, false);
  show("SPIROMETER", "START", calibrated ? "Calibrated" : "Needs calibration", "");
  delay(1200);
  webSetup();
  mode = digitalRead(PIN_SW) == HIGH ? MODE_MEASURE : MODE_CALIB;
  goIdle();
}

void loop() {
  uint32_t now = millis();
  handleSerial();
  webLoop();

  Mode m = (digitalRead(PIN_SW) == HIGH) ? MODE_MEASURE : MODE_CALIB;
  if (m != mode) { mode = m; goIdle(); Serial.println(mode == MODE_MEASURE ? "Mode: MEASURE" : "Mode: CALIBRATE"); }

  bool pressed = buttonPressed();
  if (mode == MODE_MEASURE) measureLoop(pressed, now);
  else                      calibLoop(pressed, now);

#if ENABLE_MIC
  static uint32_t lastMic = 0;
  if (state == ST_IDLE && now - lastMic > 500) {
    lastMic = now;
    int mn = 4095, mx = 0;
    for (int i = 0; i < 200; i++) {
      int v = analogRead(PIN_MIC);
      if (v < mn) mn = v;
      if (v > mx) mx = v;
    }
    Serial.printf("MIC peak-to-peak: %d\n", mx - mn);
  }
#endif

  delay(5);  // ~200 loops per second
}
