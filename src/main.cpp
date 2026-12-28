/* =============================================================================
 *  ROOM COMFORT MONITOR  (ESP32)
 * -----------------------------------------------------------------------------
 *  What it does
 *    - Reads temperature + humidity (DHT11) and works out the "feels like"
 *      temperature (heat index).
 *    - Picks a ceiling-fan speed from that and sends it to the Wi-Fi fan
 *      (Smart Life / Tuya, local protocol 3.5) using the TuyaFan library.
 *    - Shows the fan speed on a 5161AS 7-segment display.
 *    - Switches the fan's built-in light on when the room gets dark (LDR).
 *    - Controls a Mitsubishi Electric air-con over infrared:
 *        * it switches on automatically when it is too hot ("A" on display)
 *        * it switches itself off after 1 hour of use
 *    - Serves a phone dashboard (web page) with live readings and controls
 *      for the air-con, fan speed and fan light.
 *    - Manual control always wins: a button press or web tap puts that output
 *      on MANUAL, and it goes back to AUTO after 1 hour or with "Auto".
 *    - Clap switch: a double clap turns everything off (fan, light, AC) and
 *      pauses the automation; another double clap starts it again in AUTO.
 *
 *  Physical buttons
 *    AC button ..... air-con on/off (a manual OFF blocks auto-on until the room cools)
 *    Fan button .... next fan speed (0 -> 1 -> ... -> 6 -> 0), sets the fan to MANUAL
 *    Light button .. fan light on/off, sets the light to MANUAL
 *    (The buttons are ignored while the system is off by clap.)
 *
 *  Display symbols
 *    0-6 = fan speed   A = air-con needed   E = sensor error   C = connecting
 *
 *  Pins
 *    DHT11 data ......... GPIO 32
 *    7-segment a-g, dp .. GPIO 18 5 17 22 23 19 21 16 (220 ohm each)
 *    AC button .......... GPIO 26 (to GND, internal pull-up)
 *    Fan button ......... GPIO 27 (to GND, internal pull-up)
 *    Light button ....... GPIO 14 (to GND, internal pull-up)
 *    AC LED ............. GPIO 25
 *    Wi-Fi/fan LED ...... GPIO 13 (ON = Wi-Fi, fan connection or handshake failed)
 *    IR emitter ......... GPIO 33 (HW-489)
 *    Light sensor ....... GPIO 34 (HW-486 LDR, darker = higher reading)
 *    Sound sensor ....... GPIO 35 (KY-037/038 DO, HIGH on a loud sound)
 *
 *  Secrets (Wi-Fi + fan key) live in secret.h, which is NOT committed.
 * ============================================================================= */

#include <Arduino.h>
#include <WiFi.h>
#include <DHT.h>
#include <ArduinoJson.h>
#include <IRremoteESP8266.h>
#include <ir_Mitsubishi.h>
#include <WebServer.h>
#include <page_head.h>  // fixed HTML + CSS of the dashboard (PAGE_HEAD)
#include "secret.h"     // WIFI_SSID, WIFI_PASS, fanIP, FAN_DEV_ID, FAN_LOCAL_KEY
#include "TuyaFan.h"    // Tuya 3.5 local control (handshake, setDp, poll, ...)
#include "Button.h"     // debounced push button (one object per button)

// --- Latest readings (global so the web page can show them) ---
float temp = 0;              // degrees C
float humidity = 0;          // %
float feels_like_temp = 0;   // heat index, degrees C

/* =============================================================================
 *  1. PINS
 * ============================================================================= */

// 7-segment display:                     a   b   c   d   e   f   g  dp
const int SEG_PINS[8]       = {18, 5, 17, 22, 23, 19, 21, 16};
const int DHT_PIN           = 32;   // DHT11 data wire
const int ACButton          = 26;   // air-con on/off button (to GND)
const int ACled             = 25;   // lit while the air-con is on
const int wifiAndFan_led    = 13;   // lit when Wi-Fi / fan connection has a problem
const uint16_t IR_LED_PIN   = 33;   // IR emitter for the air-con
const int LDR_PIN           = 34;   // light sensor (analog input only)
const int lightButton       = 14;   // fan light on/off button (to GND)
const int fanButton         = 27;   // fan "next speed" button (to GND)
const int clapSensor        = 35;   // sound module DO (input only, module drives it)


/* =============================================================================
 *  2. SETTINGS (timings and thresholds you may want to tune)
 * ============================================================================= */

const unsigned long oneMinute = 60000;    // sensor/decision interval, and Wi-Fi wait at boot (ms)
const unsigned long tenMin    = 600000;   // after the AC turns on, keep the fan at 2 for this long (ms)
const unsigned long oneHour   = tenMin * 6;  // AC auto-off, and how long a manual override lasts (ms)
const unsigned long wifiAndFanCheckInterval = 15000;  // Wi-Fi + fan connection check (ms)

const int fanPort = 6668;                 // Tuya local port

// Clap switch
const unsigned long clapLockout    = 50;    // after a clap, ignore the sensor until it's quiet this long (ms)
const unsigned long doubleClapMin  = 200;   // 2nd clap must come at least this long after the 1st (ms)
const unsigned long doubleClapMax  = 1000;  // ... and no later than this (ms)

// Fan light (LDR): darker = HIGHER reading.
// ON above the upper threshold, OFF below the lower one, unchanged in between.
int lightLowerThreshold = 500;
int lightUpperThreshold = 1500;


/* =============================================================================
 *  3. HARDWARE OBJECTS
 * ============================================================================= */

#define DHT_TYPE DHT11            // Wokwi only has DHT22; the real board uses DHT11
DHT dht(DHT_PIN, DHT_TYPE);

IRMitsubishiAC ac(IR_LED_PIN);    // builds and sends the 18-byte Mitsubishi AC message

NetworkClient client;             // TCP connection to the fan
TuyaFan fan(client, FAN_LOCAL_KEY, FAN_DEV_ID);

Button acBtn(ACButton);           // each Button keeps its own debounce state
Button fanBtn(fanButton);
Button lightBtn(lightButton);

/* =============================================================================
 *  4. STATE VARIABLES
 * ============================================================================= */

// --- Fan speed decided by the sensor ---
int previousFanSpeed = 0;   // speed decided last time (used for hysteresis)
int currentFanSpeed  = 0;   // speed decided now: 0-6, or 7 = "A" (air-con needed)

// --- What the fan itself reports (kept in sync from its status messages) ---
bool fanOn          = false;  // DP 1, power switch
int  fanDpSpeed     = -1;     // DP 3, speed the fan remembers (-1 = not heard yet)
int  fanActualSpeed = 0;      // what the fan is really doing, 0-6 (-1 = unknown)
bool lightOn        = false;  // DP 15, fan light

// --- Manual overrides (true = MANUAL: the sensor / LDR leave it alone) ---
bool fanOverwrite   = false;           // set by a web speed tap or the fan button
bool lightOverwrite = false;           // set by the web light buttons or the light button
unsigned long fanOverwriteTime   = 0;  // when fanOverwrite was set (millis), ends after oneHour
unsigned long lightOverwriteTime = 0;  // when lightOverwrite was set (millis), ends after oneHour

// --- Air-con ---
bool ACOn            = false; // what we last told the AC (IR is one-way, no feedback)
unsigned long ACOnTime = 0;   // when the AC was last switched on (millis)
bool ACOverwrite     = false; // true after a manual OFF: stops auto-on until the room cools

// --- Connection ---
bool wifiConnected = false;
unsigned long lastReadWifiAndFan = 0;  // last Wi-Fi/fan check (millis)

// --- Messages from the fan (filled in by fan.poll) ---
uint32_t cmd;   // message type, e.g. 8 = status report, 16 = reply to requestStatus()
String json;    // message contents

// --- Sensor timer ---
unsigned long lastRead = 0;  // last sensor read (millis)
bool firstRead = true;       // true = read the sensors on the next pass (boot, or after a button press)

// --- Clap switch ---
int clapNumber = 0;               // claps counted so far in this pair (0, 1)
unsigned long previousClap = 0;   // time of the first clap of a possible double clap
// Shared with the interrupt (onClap), so volatile: always read from memory
volatile bool clapFlag = false;          // true = the ISR caught a clap that checkClap() hasn't handled
volatile unsigned long clapTime = 0;     // when that clap happened (millis)
volatile unsigned long lastClap = 0;     // last rising edge on the sensor (for the lockout)
bool systemOn = true;             // false = switched off by double clap: automation and buttons paused


/* =============================================================================
 *  5. 7-SEGMENT DISPLAY
 * ============================================================================= */

// Which segments to light for each symbol (1 = on).  Columns: a b c d e f g dp
const byte DIGITS[10][8] = {
    {1, 1, 1, 1, 1, 1, 0, 0}, // 0
    {0, 1, 1, 0, 0, 0, 0, 0}, // 1
    {1, 1, 0, 1, 1, 0, 1, 0}, // 2
    {1, 1, 1, 1, 0, 0, 1, 0}, // 3
    {0, 1, 1, 0, 0, 1, 1, 0}, // 4
    {1, 0, 1, 1, 0, 1, 1, 0}, // 5
    {1, 0, 1, 1, 1, 1, 1, 0}, // 6
    {1, 1, 1, 0, 1, 1, 1, 0}, // 7 -> "A" (air-con needed)
    {1, 0, 0, 1, 1, 1, 1, 0}, // 8 -> "E" (sensor or wiring error)
    {1, 0, 0, 1, 1, 1, 0, 0}, // 9 -> "C" (connecting to Wi-Fi)
};

// Shows one symbol (index into DIGITS) on the display
void display_fan_speed(int fan_speed)
{
  for (int i = 0; i < 8; i++)
  {
    digitalWrite(SEG_PINS[i], DIGITS[fan_speed][i] ? HIGH : LOW);
  }
}


/* =============================================================================
 *  6. FAN SPEED DECISION
 * ============================================================================= */

// Picks a fan speed from the feels-like temperature.
// Hysteresis: inside each 1-degree gap band the speed stays as it was (if it is
// one of the two neighbours), so it doesn't flicker at the boundaries.
//   <=25: 0 | 25-26: gap | <=27: 2 | 27-28: gap | <=30: 4 | 30-31: gap
//   <=33: 6 | 33-34: gap | >34: 7 ("A", air-con)
int fan_speed(float temp, int current_speed)
{
  if (ACOn && millis() - ACOnTime <= tenMin) // AC just switched on: keep fan at 2 for 10 minutes
    return 2;
  if (temp <= 25)
    return 0;
  if (temp <= 26)
    return (current_speed == 0 || current_speed == 2) ? current_speed : 2;
  if (temp <= 27)
    return 2;
  if (temp <= 28)
    return (current_speed == 2 || current_speed == 4) ? current_speed : 4;
  if (temp <= 30)
    return 4;
  if (temp <= 31)
    return (current_speed == 4 || current_speed == 6) ? current_speed : 6;
  if (temp <= 33)
    return 6;
  if (temp <= 34)
    return (current_speed == 6 || current_speed == 7) ? current_speed : 6;

  return 7;
}


/* =============================================================================
 *  7. WI-FI FAN (Tuya)
 * ============================================================================= */

// Sends a speed to the fan. Returns true if every message went out.
// Uses fanOn so DP 1 (power) is only sent when it actually changes (one beep).
bool updateFan(int speed)
{
  if (!fan.ready()) {
    return false;
  }

  if (speed == 0) {
    if (!fan.setDp(1, false)) {   // turn fan off
      return false;
    }
    fanOn = false;
    return true;
  }

  if (!fanOn) {
    if (!fan.setDp(1, true)) {    // turn fan on (only when it is off)
      return false;
    }
    fanOn = true;                 // don't wait for the reply, so DP 1 is never sent twice
  }
  return fan.setDp(3, min(speed, 6));  // speed 7 ("A") is sent as 6, the fan's maximum
}

// Reads a status message from the fan and updates fanOn, fanDpSpeed,
// fanActualSpeed and lightOn.
void updateFanStatus(const String &json)
{
  JsonDocument doc;
  if (deserializeJson(doc, json)) {      // non-zero = could not parse
    Serial.println("Fan status: bad JSON");
    return;
  }

  // Status messages keep the DPs in data.dps; some replies put them at the top
  JsonObject dps = doc["data"]["dps"];
  if (dps.isNull()) dps = doc["dps"];
  if (dps.isNull()) return;              // this message says nothing about DPs

  // A message may hold only the DPs that changed, so update only what's there.
  // Power first, so a message with both "1" and "3" is read correctly.
  if (dps["1"].is<bool>())  fanOn      = dps["1"].as<bool>();
  if (dps["3"].is<int>())   fanDpSpeed = dps["3"].as<int>();
  if (dps["15"].is<bool>()) lightOn    = dps["15"].as<bool>();

  fanActualSpeed = fanOn ? fanDpSpeed : 0;
  Serial.printf("Fan status: on=%d speed=%d -> fanActualSpeed=%d lightOn=%d\n",
                fanOn, fanDpSpeed, fanActualSpeed, lightOn);
}

// Agrees a session key with the fan, sets the status LED, and asks for a full
// status (the reply arrives later through fan.poll()).
void handshakeFan()
{
  if (fan.handshake()) {
    Serial.println("Handshake OK");
    digitalWrite(wifiAndFan_led, LOW);   // fan is usable
    fan.requestStatus();
  } else {
    Serial.println("Handshake failed");
    digitalWrite(wifiAndFan_led, HIGH);
  }
}

// Connects to the fan and handshakes. Used at boot and whenever the line drops.
void connectFan()
{
  if (!client.connect(fanIP, fanPort))
  {
    Serial.println("Failed to connect to fan");
    digitalWrite(wifiAndFan_led, HIGH);
    fan.reset();                         // mark the old session as invalid
  }
  else
  {
    Serial.println("Connected to fan");
    handshakeFan();
  }
}

// Every 15 s: keep Wi-Fi and the fan connection alive.
void checkWifiAndFan()
{
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("WiFi disconnected, reconnecting...");
    digitalWrite(wifiAndFan_led, HIGH);
    WiFi.reconnect();
    wifiConnected = false;
    return;
  }

  if (!wifiConnected)                    // Wi-Fi just came back
  {
    wifiConnected = true;
    Serial.println("WiFi reconnected");
    configTime(8 * 3600, 0, "pool.ntp.org");   // clock for the fan's messages (UTC+8)
  }

  if (!client.connected()) {
    connectFan();                        // line dropped: reconnect + handshake
  } else if (fan.ready()) {
    fan.heartbeat();                     // keep the connection from timing out (~30-40 s)
  } else {
    handshakeFan();                      // connected but no session yet: try again
  }
}


/* =============================================================================
 *  8. FAN LIGHT (LDR)
 * ============================================================================= */

// Turns the fan light on when it's dark and off when it's bright.
// Returns true if the light was switched.
bool updateLight(int lightReading)
{
  if (lightReading > lightUpperThreshold && !lightOn) {
    if (fan.setDp(15, true)) {
      lightOn = true;
      return true;
    }
  } else if (lightReading < lightLowerThreshold && lightOn) {
    if (fan.setDp(15, false)) {
      lightOn = false;
      return true;
    }
  }
  return false;   // no change
}

// Switches the fan light on or off by hand (web or button).
// Returns true if the message went out.
bool setLight(bool on) {
  if (on) {
    if (fan.setDp(15, true)) {
      lightOn = true;
      return true;
    }
  } else {
    if (fan.setDp(15, false)) {
      lightOn = false;
      return true;
    }
  }
  return false;
}

/* =============================================================================
 *  9. AIR-CON (infrared)
 * ============================================================================= */

// Sends power on/off to the AC (with the settings from setup) and updates the LED.
// Turning it on also hands the fan back to automatic, so it drops to 2.
void setAC(bool on)
{
  ACOn = on;
  on ? ac.on() : ac.off();
  ac.send();
  digitalWrite(ACled, ACOn);
  if (ACOn) {
    fanOverwrite = false;
    ACOnTime = millis();
  }
  Serial.printf("ACOn: %d\n", ACOn);
}


/* =============================================================================
 *  10. WEB PAGE (phone dashboard)
 * -----------------------------------------------------------------------------
 *  All web page code goes here: the server object, the function that builds
 *  the HTML, and the handlers for each address ("/", and later e.g. "/ac").
 *  setup() starts the server and loop() keeps it answering.
 * ============================================================================= */

WebServer server(80);

// One reading card. valueClass colours the value ("on"/"off"); cardClass places the card ("center").
String card(const String &label, const String &value,
            const String &valueClass = "", const String &cardClass = "",
            const String &extra = "")
{
  return "<div class='card " + cardClass + "'>"
         "<div class='label'>" + label + "</div>"
         "<div class='value " + valueClass + "'>" + value + "</div>" +
         extra +
         "</div>";
}

// AUTO / MANUAL tag for a card. manual = the override flag.
String modeTag(bool manual)
{
  return manual ? "<div class='mode manual'>MANUAL</div>"
                : "<div class='mode auto'>AUTO</div>";
}

// Auto button under a row of controls: lit (green) while that output is already in auto mode.
String autoButton(const String &href, bool manual)
{
  return "<a class='btn btn-auto" + String(manual ? "" : " active") +
         "' href='" + href + "'>Auto</a>";
}

String page()
{
  String h = PAGE_HEAD;

  // --- Reading cards ---
  h += "<div class='grid'>";
  h += card("Temperature", String(temp, 1) + " &deg;C");
  h += card("Humidity",    String(humidity, 0) + "%");
  h += card("Fan speed",   String(fanActualSpeed), "", "", modeTag(fanOverwrite));   // 0 = off
  h += card("Fan light",   lightOn ? "ON" : "OFF", lightOn ? "on" : "off", "", modeTag(lightOverwrite));
  h += card("Air-con",     ACOn ? "ON" : "OFF",    ACOn ? "on" : "off", "center");
  h += "</div>";

  // --- Air-con buttons ---
  h += "<h2>Air-con</h2><div>"
       "<a class='btn btn-on'  href='/onAC'>AC On</a>"
       "<a class='btn btn-off' href='/offAC'>AC Off</a>"
       "</div>";

  // --- Fan speed buttons 0-6 (current speed highlighted) ---
  h += "<h2>Fan speed (0 = off)</h2><div class='speeds'>";
  for (int i = 0; i <= 6; i++) {
    h += "<a class='speed";
    if (i == fanActualSpeed) h += " current";
    h += "' href='/fan?speed=" + String(i) + "'>" + String(i) + "</a>";
  }
  h += "</div>";
  h += autoButton("/autoFan", fanOverwrite);       // under the speed buttons

  // --- Fan light buttons ---
  h += "<h2>Fan light</h2><div>";
  h += "<a class='btn btn-on'  href='/onLight'>Light On</a>"
       "<a class='btn btn-off' href='/offLight'>Light Off</a>"
       "</div>";
  h += autoButton("/autoLight", lightOverwrite);   // under the light buttons

  h += "</body></html>";
  return h;
}

// Sends the phone back to the dashboard after a button (303 = "go to /")
void sendHome() {
  server.sendHeader("Location", "/");
  server.send(303);
}


/* =============================================================================
 *  11. CLAP SWITCH
 * ============================================================================= */

// Interrupt (ISR): runs the instant the sensor goes LOW -> HIGH, even while
// the loop is busy, so no clap is missed. Keep it tiny: just leave a note.
// The lockout restarts on every edge, so one clap (a burst of edges, plus its
// echo) counts only once.
void IRAM_ATTR onClap()
{
  unsigned long now = millis();
  if (now - lastClap > clapLockout) {
    clapTime = now;
    clapFlag = true;
  }
  lastClap = now;
}

// Turns everything off: fan light, fan and air-con.
void systemOff()
{
  if (lightOn) {
    setLight(false);                 // updates lightOn itself if the send works
  }
  if (fanOn) {
    if (updateFan(0)) {
      fanActualSpeed = 0;
      display_fan_speed(0);
    }
  }
  if (ACOn) {
    setAC(false);
  }
}

// Counts claps and toggles the whole system on a double clap.
void checkClap()
{
  if (!clapFlag) return;             // no new clap from the ISR
  clapFlag = false;

  clapNumber++;
  unsigned long gap = clapTime - previousClap;

  if (clapNumber == 2 && gap > doubleClapMin && gap < doubleClapMax) {
    Serial.println("Clapped twice!");
    systemOn = !systemOn;
    if (systemOn) {
      // back on: everything in AUTO, decide straight away
      fanOverwrite   = false;
      lightOverwrite = false;
      ACOverwrite    = false;
      firstRead      = true;
    } else {
      systemOff();
    }
    clapNumber = 0;
  } else {
    // first clap (or the gap was wrong): start a new pair from this clap
    previousClap = clapTime;
    clapNumber = 1;
    Serial.println("Clapped");
  }
  Serial.printf("System on: %d\n", systemOn);
}


/* =============================================================================
 *  12. SETUP
 * ============================================================================= */

void setup()
{
  Serial.begin(115200);

  // --- Pins ---
  for (int i = 0; i < 8; i++)
    pinMode(SEG_PINS[i], OUTPUT);
  pinMode(ACled, OUTPUT);
  pinMode(wifiAndFan_led, OUTPUT);
  pinMode(clapSensor, INPUT);       // the module drives DO, so no pull-up
  attachInterrupt(digitalPinToInterrupt(clapSensor), onClap, RISING);  // a clap = LOW -> HIGH

  // --- Wi-Fi (wait up to 1 minute, showing "C") ---
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setAutoReconnect(true);

  while (WiFi.status() != WL_CONNECTED && millis() < oneMinute)
  {
    display_fan_speed(9);   // "C"
    delay(1000);
    Serial.println("Connecting to WiFi...");
  }

  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("Failed to connect to WiFi");   // the 15 s check keeps retrying
    digitalWrite(wifiAndFan_led, HIGH);
  }
  else
  {
    Serial.println("Connected to WiFi");
    Serial.print("IP address: ");
    Serial.println(WiFi.localIP());
    wifiConnected = true;
    configTime(8 * 3600, 0, "pool.ntp.org");       // UTC+8

    connectFan();
  }

  // --- Sensors ---
  dht.begin();

  // --- Buttons (INPUT_PULLUP, pressed = LOW) ---
  acBtn.begin();
  fanBtn.begin();
  lightBtn.begin();

  // --- Air-con settings (sent with every on/off; the AC takes the whole state) ---
  ac.begin();
  ac.setMode(kMitsubishiAcCool);
  ac.setTemp(26);
  ac.setFan(3);
  ac.setVane(kMitsubishiAcVaneLow);               // fixed up/down angle, no swing
  ac.setWideVane(kMitsubishiAcWideVaneMiddle);    // fixed left/right angle

  // --- Webpage ---
  Serial.print("\nOpen http://");
  Serial.println(WiFi.localIP());
  server.on("/",    []() { server.send(200, "text/html", page()); });
  server.on("/onAC",    []() { setAC(true); firstRead = true; ACOverwrite = false; sendHome(); });
  server.on("/offAC",   []() { setAC(false); firstRead = true; ACOverwrite = true; sendHome(); });
  server.on("/onLight", []() { if (setLight(true)) { lightOverwrite = true; lightOverwriteTime = millis(); } sendHome(); });
  server.on("/offLight", []() { if (setLight(false)) { lightOverwrite = true; lightOverwriteTime = millis(); } sendHome(); });
  server.on("/fan", []() {
    String s = server.arg("speed");
    if (s.length() != 1 || s[0] < '0' || s[0] > '6') { sendHome(); return; }  // only "0".."6"
    int speed = s.toInt();   // "/fan?speed=3" -> 3
    if (updateFan(speed)) {
      fanOverwrite = true;
      fanOverwriteTime = millis();
      fanActualSpeed = speed;
      if (speed > 0) fanDpSpeed = speed;
      display_fan_speed(speed);
    }
    sendHome();
  });
  server.on("/autoFan", []() { fanOverwrite = false; firstRead = true; sendHome(); });
  server.on("/autoLight", []() { lightOverwrite = false; firstRead = true; sendHome(); });
  server.begin();
}

/* =============================================================================
 *  13. LOOP
 * ============================================================================= */

void loop()
{
  server.handleClient();

  // --- A. Wi-Fi + fan connection, every 15 s (also while off, to keep the link alive) ---
  if (millis() - lastReadWifiAndFan >= wifiAndFanCheckInterval)
  {
    lastReadWifiAndFan = millis();
    checkWifiAndFan();
  }

  // --- B. Listen to the fan every pass, so no message is missed ---
  if (fan.poll(cmd, json)) {
    Serial.printf("Fan poll: cmd=%lu, json=%s\n", cmd, json.c_str());
    if (cmd == TuyaFan::CMD_STATUS || cmd == TuyaFan::CMD_QUERY) {
      updateFanStatus(json);
    }
  }

  // --- Clap switch: a double clap turns everything off / back on ---
  checkClap();
  if (!systemOn) return;             // off: no buttons, timers or automation

  // --- C. Buttons: checked every pass so quick presses are not missed ---
  if (acBtn.pressed())
  {
    setAC(!ACOn);
    ACOverwrite = !ACOn;   // manual OFF blocks auto-on; manual ON clears it
    firstRead = true;      // re-decide the fan speed straight away
  }

  if (fanBtn.pressed()) {  // next speed, 6 wraps round to 0 (off)
    int nextFanSpeed = fanActualSpeed + 1;
    if (nextFanSpeed > 6) nextFanSpeed = 0;
    if (updateFan(nextFanSpeed)) {
      fanOverwrite = true;
      fanOverwriteTime = millis();
      fanActualSpeed = nextFanSpeed;
      if (nextFanSpeed > 0) fanDpSpeed = nextFanSpeed;
      display_fan_speed(nextFanSpeed);
    }
  }

  if (lightBtn.pressed()) {  // toggle the fan light
    if (setLight(!lightOn)) {
      lightOverwrite = true;
      lightOverwriteTime = millis();
    }
  }

  // --- D. Timers: AC auto-off and overrides expire after 1 hour ---
  if (ACOn && millis() - ACOnTime >= oneHour) {
    setAC(false);
    ACOverwrite = false;
  }

  if (fanOverwrite && millis() - fanOverwriteTime >= oneHour) fanOverwrite = false;

  if (lightOverwrite && millis() - lightOverwriteTime >= oneHour) lightOverwrite = false;

  // --- E. Sensors + decisions, once a minute (or right away if firstRead) ---
  if (!firstRead && millis() - lastRead < oneMinute)
    return;
  firstRead = false;
  lastRead = millis();

  // E1. Fan light (skipped while the light is on MANUAL)
  const int lightReading = analogRead(LDR_PIN);
  if (!lightOverwrite) {
    if (updateLight(lightReading)) {
      Serial.printf("Light status: lightOn=%d\n", lightOn);
    }
    Serial.printf("Light reading: %d\n", lightReading);
  }

  // E2. Temperature + humidity
  float t = dht.readTemperature();   // degrees C
  float h = dht.readHumidity();      // % humidity
  if (isnan(t) || isnan(h))
  {
    display_fan_speed(8);            // "E"
    return;
  }
  temp = t;
  humidity = h;
  feels_like_temp = dht.computeHeatIndex(temp, humidity, false);
  Serial.printf("Temperature: %.2f C   Humidity: %.2f %%\n", temp, humidity);
  Serial.printf("Feels like: %.2f C\n", feels_like_temp);

  // E3. Decide the fan speed
  currentFanSpeed = fan_speed(feels_like_temp, previousFanSpeed);

  // E4. Too hot: switch the AC on automatically (unless turned off by hand)
  if (currentFanSpeed == 7 && !ACOn && !ACOverwrite) {
    setAC(true);
    currentFanSpeed = 2;             // fan drops to 2 while the AC cools the room
  }

  // Room has cooled: a manual OFF no longer blocks the next auto-on
  if (ACOverwrite && currentFanSpeed < 7) ACOverwrite = false;

  // E5. Send the speed to the fan if it differs from what the fan is doing (AUTO only)
  if (min(currentFanSpeed, 6) != fanActualSpeed && fan.ready() && !fanOverwrite) {
    if (updateFan(currentFanSpeed)) {
      fanActualSpeed = min(currentFanSpeed, 6);
    }
  }

  // E6. Remember and show (on MANUAL, show the speed the fan is really on)
  previousFanSpeed = currentFanSpeed;
  if (!fanOverwrite) {
    display_fan_speed(currentFanSpeed);
  } else {
    display_fan_speed(fanActualSpeed);
  }
}
