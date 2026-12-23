// Desk enroller on an ESP32-C3 SuperMini: type a flat, tap a card, done.
// All decisions are in lib/enroller_core and on the server; this file only connects them to
// the screen, buttons, reader, buzzer and WiFi. Wiring: docs/enroller.md.
#include <Arduino.h>
#include <HTTPClient.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <time.h>

#include "../certs.h"
#include "battery.h"
#include "flow.h"
#include "rdm6300.h"
#include "screens.h"
#include "secrets.h"
#include "sha256.h"

using namespace enroller;

// GPIO 2, 8 and 9 decide how the C3 boots, so nothing is wired to them.
// BATTERY has to be one of the analog pins, 0-4.
static const int BATTERY = 0, LCD_CS = 1, LCD_DC = 3, RDM_RX = 4, I2C_SDA = 5, I2C_SCL = 6, LCD_SCK = 7,
                 LCD_MOSI = 10, BUZZER = 20, LCD_LIGHT = 21;
static const int LIGHT_CH = 0, BUZZER_CH = 2;  // on different timers
static const uint32_t DIM_AFTER_MS = 30000, DARK_AFTER_MS = 120000;  // on the PIN screen

static Flow flow;
static Rdm6300 reader;
static CardOnce once;
static KeyDebounce debounce;
static Battery battery;
static HardwareSerial rdm(1);
static String deviceId;

// ---------- screen (ST7789, 240x240) ----------
static const int STRIP = 40;
static uint16_t strip[240 * STRIP];
static const SPISettings LCD_SPI(40000000, MSBFIRST, SPI_MODE0);

static void lcd(uint8_t command, std::initializer_list<uint8_t> data = {}) {
  SPI.beginTransaction(LCD_SPI);
  digitalWrite(LCD_CS, LOW);
  digitalWrite(LCD_DC, LOW);
  SPI.write(command);
  digitalWrite(LCD_DC, HIGH);
  for (uint8_t d : data) SPI.write(d);
  digitalWrite(LCD_CS, HIGH);
  SPI.endTransaction();
}

static void lcdBegin() {
  pinMode(LCD_CS, OUTPUT);
  pinMode(LCD_DC, OUTPUT);
  digitalWrite(LCD_CS, HIGH);
  SPI.begin(LCD_SCK, -1, LCD_MOSI, -1);
  delay(150);  // RES has its own resistor and capacitor, no pin
  lcd(0x01);   // reset
  delay(150);
  lcd(0x11);  // wake up
  delay(120);
  lcd(0x3A, {0x55});  // 16-bit colour
  lcd(0x36, {0x00});  // upright
  lcd(0x21);          // these panels show colours inverted without it
  lcd(0x29);          // on
}

static void drawScreen(const View& view, uint32_t ms) {
  std::string id = deviceId.c_str();
  for (int y = 0; y < 240; y += STRIP) {
    Canvas c(strip, y, STRIP);
    draw(c, view, ms, id, battery.percent());
    lcd(0x2A, {0, 0, 0, 239});
    lcd(0x2B, {0, (uint8_t)y, 0, (uint8_t)(y + STRIP - 1)});
    SPI.beginTransaction(LCD_SPI);
    digitalWrite(LCD_CS, LOW);
    digitalWrite(LCD_DC, LOW);
    SPI.write(0x2C);
    digitalWrite(LCD_DC, HIGH);
    SPI.writePixels(strip, sizeof strip);
    digitalWrite(LCD_CS, HIGH);
    SPI.endTransaction();
  }
}

// ---------- buttons (PCF8574: P0-P3 rows, P4-P6 columns) ----------
static uint8_t pcfAddress = 0;

static void pcfBegin() {
  Wire.begin(I2C_SDA, I2C_SCL, 100000);
  // PCF8574 modules answer at 0x20-0x27, PCF8574A ones at 0x38-0x3F.
  for (uint8_t a = 0x20; a < 0x40 && !pcfAddress; a = a == 0x27 ? 0x38 : a + 1) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) pcfAddress = a;
  }
  Serial.printf("keypad chip: %s 0x%02X\n", pcfAddress ? "found at" : "NOT FOUND", pcfAddress);
}

static char rawKey() {
  static const char KEYS[4][4] = {"123", "456", "789", "*0#"};
  if (!pcfAddress) return 0;
  char found = 0;
  for (int row = 0; row < 4; row++) {
    Wire.beginTransmission(pcfAddress);
    Wire.write((uint8_t)(0xFF & ~(1 << row)));
    if (Wire.endTransmission() != 0 || Wire.requestFrom(pcfAddress, (uint8_t)1) != 1) return 0;
    uint8_t in = Wire.read();
    for (int col = 0; col < 3; col++)
      if (!(in & (0x10 << col))) {
        if (found) return 0;  // two at once: ignore
        found = KEYS[row][col];
      }
  }
  return found;
}

// ---------- buzzer ----------
struct Note { uint16_t hz, ms; };
static const Note *tune = nullptr;
static uint32_t noteEnds = 0;

static void play(Sound s) {
  static const Note KEY[] = {{2400, 15}, {0, 0}}, CARD[] = {{1800, 50}, {0, 0}},
                    GOOD[] = {{1568, 90}, {2093, 160}, {0, 0}}, ASK[] = {{1568, 90}, {0, 80}, {1568, 90}, {0, 0}},
                    BAD[] = {{330, 350}, {0, 0}};
  if (s == Sound::None) return;
  tune = s == Sound::Key ? KEY : s == Sound::Card ? CARD : s == Sound::Good ? GOOD : s == Sound::Ask ? ASK : BAD;
  ledcWriteTone(BUZZER_CH, tune->hz);
  noteEnds = millis() + tune->ms;
}

static void buzzerTask() {
  if (!tune || (int32_t)(millis() - noteEnds) < 0) return;
  tune++;
  ledcWriteTone(BUZZER_CH, tune->hz);
  if (!tune->ms) tune = nullptr;
  else noteEnds = millis() + tune->ms;
}

// ---------- server, in its own task so the screen keeps moving ----------
static QueueHandle_t requests, replies;  // hold pointers

static Reply post(const Request& r) {
  static WiFiClientSecure secure;
  static WiFiClient plain;
  String url = String(SECRET_BASE_URL) + "/device/" + deviceId + "/enroll/" + r.path().c_str();
  bool tls = url.startsWith("https");
  if (tls) secure.setCACert(ROOT_CA);
  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(15000);
  if (!http.begin(tls ? (WiFiClient&)secure : plain, url)) return Reply();
  const char* keep[] = {"Retry-After"};
  http.collectHeaders(keep, 1);
  http.addHeader("X-Device-Secret", SECRET_DEVICE_SECRET);
  http.addHeader("Content-Type", "application/json");
  int status = http.POST(String(r.body().c_str()));
  String body = status > 0 ? http.getString() : String();
  uint32_t retry = (uint32_t)http.header("Retry-After").toInt();
  http.end();
  // Never log the body: it holds the PIN.
  Serial.printf("%s -> %d, free memory %u\n", r.path().c_str(), status, ESP.getFreeHeap());
  return Reply::parse(status, body.c_str(), retry);
}

static void serverTask(void*) {
  for (;;) {
    Request* r = nullptr;
    xQueueReceive(requests, &r, portMAX_DELAY);
    Reply* answer = new Reply(post(*r));
    delete r;
    xQueueSend(replies, &answer, portMAX_DELAY);
  }
}

// Online means WiFi, and for https also the time: certificates can't be checked without it.
static bool online() {
  if (WiFi.status() != WL_CONNECTED) return false;
  return strncmp(SECRET_BASE_URL, "https", 5) != 0 || time(nullptr) > 1700000000;
}

void setup() {
  Serial.begin(115200);
  uint64_t mac = ESP.getEfuseMac();
  char id[17];
  snprintf(id, sizeof id, "%04X%08X", (uint16_t)(mac >> 32), (uint32_t)mac);
  deviceId = id;

  ledcSetup(LIGHT_CH, 5000, 8);
  ledcAttachPin(LCD_LIGHT, LIGHT_CH);
  ledcSetup(BUZZER_CH, 2000, 10);
  ledcAttachPin(BUZZER, BUZZER_CH);
  ledcWriteTone(BUZZER_CH, 0);

  analogReadMilliVolts(BATTERY);
  lcdBegin();
  drawScreen(flow.view(), 0);
  ledcWrite(LIGHT_CH, 255);

  pcfBegin();
  rdm.begin(9600, SERIAL_8N1, RDM_RX, -1);

  requests = xQueueCreate(1, sizeof(Request*));
  replies = xQueueCreate(1, sizeof(Reply*));
  xTaskCreate(serverTask, "server", 10240, nullptr, 1, nullptr);

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASSWORD);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);  // many SuperMinis drop out at full power
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
}

void loop() {
  static View shown;
  static uint32_t shownAt = 0, drawnAt = 0, keysAt = 0, wifiAt = 0;
  static int light = 255, shownBattery = Battery::UNKNOWN;
  static uint32_t batteryAt = 0;
  uint32_t now = millis();

  static bool announced = false;
  if (!announced && now > 2000) {  // the USB serial port needs a moment after a reset
    announced = true;
    Serial.printf("\nDesk enroller, DEVICE_ID=%s, server %s\n", deviceId.c_str(), SECRET_BASE_URL);
  }

  if (WiFi.status() == WL_CONNECTED) wifiAt = now;
  else if (now - wifiAt > 20000) {  // auto-reconnect gives up on some errors
    wifiAt = now;
    WiFi.disconnect();
    WiFi.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASSWORD);
  }
  flow.online(online(), now);

  if (now - keysAt >= 5) {
    keysAt = now;
    if (char k = debounce.feed(rawKey(), now)) {
      if (light == 0) flow.wake(now);  // can't be read in the dark, so it only turns the light on
      else flow.key(k, now);
    }
  }

  uint32_t code;
  while (rdm.available())
    if (reader.feed((uint8_t)rdm.read(), code) && once.isNew(code, now)) {
      Serial.println("card read");
      flow.card(ac::toHex(ac::sha256(SECRET_TAG_SALT + std::to_string(code))), now);
    }

  Reply* answer;
  if (xQueueReceive(replies, &answer, 0) == pdTRUE) {
    flow.reply(*answer, now);
    delete answer;
  }
  Request request;
  if (flow.takeRequest(request)) {
    Request* copy = new Request(request);
    xQueueSend(requests, &copy, portMAX_DELAY);
  }
  flow.tick(now);
  play(flow.takeSound());
  buzzerTask();

  if (now - batteryAt >= 1000 || batteryAt == 0) {
    batteryAt = now;
    battery.sample(2 * analogReadMilliVolts(BATTERY));  // two equal resistors halve it
  }

  const View& view = flow.view();
  if (!(view == shown) || drawnAt == 0 || battery.percent() != shownBattery) {
    shownBattery = battery.percent();
    if (view.screen != shown.screen) shownAt = now;
    shown = view;
    drawScreen(shown, now - shownAt);
    drawnAt = now;
  } else if (animated(shown.screen) && now - drawnAt >= 80) {
    drawScreen(shown, now - shownAt);
    drawnAt = now;
  }

  uint32_t idle = view.screen == Screen::Pin ? flow.idleMs(now) : 0;
  int want = idle > DARK_AFTER_MS ? 0 : idle > DIM_AFTER_MS ? 20 : 255;
  if (want != light) ledcWrite(LIGHT_CH, light = want);
  delay(1);
}
