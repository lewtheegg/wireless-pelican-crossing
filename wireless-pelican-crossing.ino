#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_now.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <driver/i2s.h>
#include <math.h>

// ==========================================================
// UNCOMMENT ONLY ONE ROLE BEFORE FLASHING EACH BOARD:
// ==========================================================
// #define BOARD_ROLE UNIT_TRAFFIC_LIGHT
// #define BOARD_ROLE UNIT_PEDESTRIAN_MAN
 #define BOARD_ROLE UNIT_BUTTON
// ==========================================================

#define UNIT_TRAFFIC_LIGHT  1
#define UNIT_PEDESTRIAN_MAN 2
#define UNIT_BUTTON         3

#define WIFI_CHANNEL 1

// ----------------------------------------------------------
// WIFI LOGIN
// Leave AP_PASSWORD as "" for an OPEN network (no password to type,
// portal pops up automatically). Set e.g. "password123" to lock it.
// ----------------------------------------------------------
const char* AP_SSID     = "Traffic-Light-Control";
const char* AP_PASSWORD = "password12345";

// ----------------------------------------------------------
// UK PELICAN CROSSING TIMINGS (ms)
//   Vehicles:   GREEN -> AMBER (3s) -> RED -> FLASHING AMBER -> GREEN
//   Pedestrian: RED MAN -> GREEN MAN (steady) -> FLASHING GREEN -> RED MAN
//   Flashing green man runs at the same time as vehicle flashing amber.
//   6s flashing phase is the documented standard for this period.
// ----------------------------------------------------------
const unsigned long T_MIN_VEH_GREEN   = 6000;  // min vehicle green after a crossing before next stop
const unsigned long T_VEH_AMBER       = 3000;  // steady amber to vehicles
const unsigned long T_ALL_RED         = 1000;  // clearance: vehicle red, man still red
const unsigned long T_GREEN_MAN       = 6000;  // steady green man
const unsigned long T_FLASHING_CLEAR  = 6000;  // flashing green man / flashing amber
const unsigned long FLASH_HALF_PERIOD = 500;   // 1 Hz flash

// Pin Mapping for ESP32-RELAY04
#define RELAY_1 32 // Veh Red    | Ped Red Man   | Button WAIT Lamp
#define RELAY_2 33 // Veh Amber  | Ped Green Man | Unused
#define RELAY_3 25 // Veh Green  | Unused        | Unused
#define RELAY_4 26 // Unused

#define INPUT_BUTTON_PIN 4 // Push button input (Button Unit only) - NO or NC both work, see below

// ----------------------------------------------------------
// AUDIO (MAX98357A) - Button unit only.
// These three GPIOs work on the ESP32-RELAY04 board this was built on.
// If your relay board is different, check they are free before flashing.
// ----------------------------------------------------------
#define I2S_BCLK_PIN 27
#define I2S_LRC_PIN  14
#define I2S_DOUT_PIN 13

const int   BEEP_FREQ_HZ   = 3000;   // tone frequency
const int   AUDIO_SAMPLE_RATE = 16000;
const int   BEEP_AMPLITUDE_MAX = 12000; // ceiling at 100% volume, out of 32767 - turn down if it clips
const unsigned long BEEP_ON_MS  = 150; // beep envelope: on/off cadence
const unsigned long BEEP_OFF_MS = 150;

#if BOARD_ROLE == UNIT_BUTTON
  WebServer server(80);
  DNSServer dnsServer;
  int audioVolume = 30; // 0-100, 0 = silent
  float beepPhase = 0.0;

  // Polarity-agnostic button support: whatever the pin reads at boot
  // (with the switch untouched) is "idle". Works with either a
  // normally-open (NO) or normally-closed (NC) contact - no need to
  // know which one you're wiring on site.
  bool buttonIdleState = HIGH;
#endif

typedef struct struct_message {
  uint8_t senderID;
  uint8_t mode; // 0 = AUTO, 1 = MANUAL
  bool vRed;
  bool vAmber;
  bool vGreen;
  bool pRed;
  bool pGreen;
  bool pWait;
} struct_message;

struct_message outgoingMsg;
struct_message incomingMsg;

uint8_t broadcastAddress[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

uint8_t currentMode = 0; // 0 = AUTO, 1 = MANUAL

bool stateVehRed = false;
bool stateVehAmber = false;
bool stateVehGreen = true;
bool statePedRed = true;
bool statePedGreen = false;
bool statePedWait = false;

enum SystemState {
  STATE_IDLE,          // Veh green, red man
  STATE_WAITING,       // Button pressed, WAIT lit, waiting for min vehicle green
  STATE_VEH_AMBER,     // Veh amber
  STATE_ALL_RED,       // Veh red, red man (short clearance)
  STATE_GREEN_MAN,     // Veh red, steady green man
  STATE_FLASHING       // Veh flashing amber, flashing green man
};
SystemState currentState = STATE_IDLE;
unsigned long stateTimer = 0;
unsigned long lastCycleEnd = 0;
bool hasCycled = false;

void setRelay(uint8_t pin, bool turnOn) {
  digitalWrite(pin, turnOn ? HIGH : LOW);
}

void applyLocalRelays() {
  #if BOARD_ROLE == UNIT_TRAFFIC_LIGHT
    setRelay(RELAY_1, stateVehRed);
    setRelay(RELAY_2, stateVehAmber);
    setRelay(RELAY_3, stateVehGreen);
  #elif BOARD_ROLE == UNIT_PEDESTRIAN_MAN
    setRelay(RELAY_1, statePedRed);
    setRelay(RELAY_2, statePedGreen);
  #elif BOARD_ROLE == UNIT_BUTTON
    setRelay(RELAY_1, statePedWait);
  #endif
}

void syncSystemState() {
  outgoingMsg.senderID = BOARD_ROLE;
  outgoingMsg.mode = currentMode;
  outgoingMsg.vRed = stateVehRed;
  outgoingMsg.vAmber = stateVehAmber;
  outgoingMsg.vGreen = stateVehGreen;
  outgoingMsg.pRed = statePedRed;
  outgoingMsg.pGreen = statePedGreen;
  outgoingMsg.pWait = statePedWait;

  esp_now_send(broadcastAddress, (uint8_t *)&outgoingMsg, sizeof(outgoingMsg));
  applyLocalRelays();
}

void OnDataRecv(const esp_now_recv_info_t *recvInfo, const uint8_t *incomingData, int len) {
  if (len != sizeof(incomingMsg)) return;
  memcpy(&incomingMsg, incomingData, sizeof(incomingMsg));
  if (incomingMsg.senderID != UNIT_BUTTON) return;

  currentMode = incomingMsg.mode;
  stateVehRed = incomingMsg.vRed;
  stateVehAmber = incomingMsg.vAmber;
  stateVehGreen = incomingMsg.vGreen;
  statePedRed = incomingMsg.pRed;
  statePedGreen = incomingMsg.pGreen;
  statePedWait = incomingMsg.pWait;

  applyLocalRelays();
}

#if BOARD_ROLE == UNIT_BUTTON

void requestCrossing() {
  if (currentMode == 0 && currentState == STATE_IDLE) {
    currentState = STATE_WAITING;
    stateTimer = millis();
  }
}

// ----------------------------------------------------------
// AUDIO
// Generates a short chunk of sine-wave tone each call and pushes it to
// the MAX98357A over I2S without blocking. Call this every loop().
// ----------------------------------------------------------
void setupAudio() {
  i2s_config_t i2s_cfg = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = AUDIO_SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = 0,
    .dma_buf_count = 4,
    .dma_buf_len = 128,
    .use_apll = false
  };
  i2s_pin_config_t pin_cfg = {
    .bck_io_num = I2S_BCLK_PIN,
    .ws_io_num = I2S_LRC_PIN,
    .data_out_num = I2S_DOUT_PIN,
    .data_in_num = I2S_PIN_NO_CHANGE
  };
  i2s_driver_install(I2S_NUM_0, &i2s_cfg, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &pin_cfg);
}

bool shouldBeepNow(unsigned long now) {
  if (audioVolume <= 0) return false;
  if (currentMode != 0) return false;           // audio only follows AUTO sequence
  if (currentState != STATE_GREEN_MAN) return false; // beep only during steady green man
  return ((now % (BEEP_ON_MS + BEEP_OFF_MS)) < BEEP_ON_MS);
}

void audioTask(unsigned long now) {
  const int CHUNK = 64; // samples per call, small enough to stay non-blocking
  int16_t buf[CHUNK * 2]; // stereo interleaved (L,R duplicated)

  if (shouldBeepNow(now)) {
    int amplitude = (int)(BEEP_AMPLITUDE_MAX * (audioVolume / 100.0f));
    float step = 2.0 * PI * BEEP_FREQ_HZ / AUDIO_SAMPLE_RATE;
    for (int i = 0; i < CHUNK; i++) {
      int16_t sample = (int16_t)(sinf(beepPhase) * amplitude);
      buf[i * 2]     = sample; // left
      buf[i * 2 + 1] = sample; // right
      beepPhase += step;
      if (beepPhase > 2.0 * PI) beepPhase -= 2.0 * PI;
    }
  } else {
    memset(buf, 0, sizeof(buf)); // silence
    beepPhase = 0.0;
  }

  size_t bytesWritten = 0;
  i2s_write(I2S_NUM_0, buf, sizeof(buf), &bytesWritten, 0); // 0 = don't block
}

const char HTML_PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Traffic Controller</title>
  <style>
    body { font-family: Arial, sans-serif; text-align: center; background: #111; color: #fff; margin:0; padding:15px; }
    h2 { color: #f39c12; margin-bottom: 5px; }
    h3 { margin: 4px 0 8px 0; }
    .flex-container { display: flex; justify-content: center; gap: 10px; margin-bottom: 15px; flex-wrap: wrap; }
    .housing { background: #222; border: 3px solid #444; border-radius: 8px; padding: 10px; width: 90px; }
    .housing small { display: block; color: #aaa; font-size: 10px; letter-spacing: 1px; }

    .bulb { width: 50px; height: 50px; border-radius: 50%; margin: 8px auto; background: #111; border: 2px solid #444; }
    .manual .bulb, .manual .lens, .manual .wait-panel { cursor: pointer; border-color: #888; }
    .bulb.red.on { background: #ff2a2a; box-shadow: 0 0 15px #ff2a2a; }
    .bulb.amber.on { background: #ffaa00; box-shadow: 0 0 15px #ffaa00; }
    .bulb.green.on { background: #00ff66; box-shadow: 0 0 15px #00ff66; }

    /* Pedestrian lenses: dot-matrix figure, only lit pixels shown */
    .lens { width:50px; height:50px; border-radius: 50%; margin: 8px auto; background:#111; border:2px solid #444; display:flex; align-items:center; justify-content:center; }
    .lens svg { width: 30px; height: 30px; }
    .lens .dot { fill:none; }
    .lens.red.on .dot.lit { fill:#ff2a2a; }
    .lens.green.on .dot.lit { fill:#00ff8c; }
    .lens.red.on svg { filter: drop-shadow(0 0 4px #ff2a2a); }
    .lens.green.on svg { filter: drop-shadow(0 0 4px #00ff8c); }

    /* Button unit WAIT panel - backlit text, not a lamp */
    .wait-panel { width:74px; height:34px; margin:10px auto; background:#000; border:1px solid #555; border-radius:3px;
                  display:flex; align-items:center; justify-content:center; font-weight:bold; font-size:13px;
                  letter-spacing:1px; color:#3a3a3a; }
    .wait-panel.on { color:#fff; text-shadow: 0 0 6px #fff, 0 0 12px #fff; background:#151515; }

    .card { background: #1c1c1c; padding: 12px; margin: 10px auto; max-width: 380px; border-radius: 8px; border: 1px solid #333; }
    .btn { width: 100%; padding: 14px; font-size: 15px; font-weight: bold; color: white; border: none; border-radius: 5px; cursor: pointer; margin: 5px 0; }
    .btn-mode { background: #2980b9; }
    .btn-trigger { background: #27ae60; }
    .vol-row { display: flex; align-items: center; gap: 10px; margin: 8px 0 2px; }
    .vol-row input[type=range] { flex: 1; }
    .vol-label { font-size: 13px; color: #ccc; min-width: 60px; text-align: left; }
    .group { margin-bottom: 12px; }
    .group-title { font-size: 12px; color: #f39c12; text-align: left; margin-bottom: 4px; letter-spacing: 1px; }
    .grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; }
    .grid2 { display: grid; grid-template-columns: repeat(2, 1fr); gap: 8px; }
    .grid1 { display: grid; grid-template-columns: 1fr; gap: 8px; }
    .tgl { padding: 12px 4px; font-size: 13px; font-weight: bold; border-radius: 4px; border: 1px solid #555; background: #2a2a2a; color: white; cursor: pointer; }
    .tgl.active { background: #f39c12; color: #000; border-color: #f39c12; }
    #conn { font-size: 12px; color: #2ecc71; }
    #conn.bad { color: #e74c3c; }
  </style>
</head>
<body>
  <h2>Traffic Light Control</h2>
  <p>Mode: <b id="modeTxt" style="color:#2ecc71;">AUTO</b> &nbsp; <span id="conn">&#9679; connected</span></p>

  <div class="flex-container" id="lights">
    <div class="housing">
      <small>TRAFFIC LIGHT</small>
      <div id="vRed" class="bulb red" onclick="bulb('vRed')"></div>
      <div id="vAmber" class="bulb amber" onclick="bulb('vAmber')"></div>
      <div id="vGreen" class="bulb green" onclick="bulb('vGreen')"></div>
    </div>
    <div class="housing">
      <small>PED UNIT</small>
      <div id="pRed" class="lens red" onclick="bulb('pRed')"></div>
      <div id="pGreen" class="lens green" onclick="bulb('pGreen')"></div>
    </div>
    <div class="housing">
      <small>BUTTON UNIT</small>
      <div id="pWait" class="wait-panel" onclick="bulb('pWait')">WAIT</div>
    </div>
  </div>

  <div class="card">
    <button class="btn btn-mode" onclick="act('/toggleMode')">Toggle AUTO / MANUAL</button>
    <button class="btn btn-trigger" id="cycBtn" onclick="act('/triggerCycle')">Request Crossing</button>
    <div class="vol-row">
      <span class="vol-label" id="volLabel">Sound: 80%</span>
      <input type="range" min="0" max="100" value="80" id="volSlider" oninput="onVolInput(this.value)">
    </div>
  </div>

  <div class="card" id="manBox" style="display:none;">
    <h3>Manual Lamp Control</h3>

    <div class="group">
      <div class="group-title">TRAFFIC LIGHT UNIT</div>
      <div class="grid">
        <button class="tgl" id="b_vRed" onclick="act('/toggle?t=vRed')">RED</button>
        <button class="tgl" id="b_vAmber" onclick="act('/toggle?t=vAmber')">AMBER</button>
        <button class="tgl" id="b_vGreen" onclick="act('/toggle?t=vGreen')">GREEN</button>
      </div>
    </div>

    <div class="group">
      <div class="group-title">PEDESTRIAN UNIT</div>
      <div class="grid2">
        <button class="tgl" id="b_pRed" onclick="act('/toggle?t=pRed')">RED MAN</button>
        <button class="tgl" id="b_pGreen" onclick="act('/toggle?t=pGreen')">GREEN MAN</button>
      </div>
    </div>

    <div class="group">
      <div class="group-title">BUTTON UNIT</div>
      <div class="grid1">
        <button class="tgl" id="b_pWait" onclick="act('/toggle?t=pWait')">WAIT PANEL</button>
      </div>
    </div>
  </div>

<script>
var busy = false;
var manual = false;
var volDebounce = null;
var volTouched = false;

// Dot-matrix pedestrian figure - same pose used for both red and green lenses.
var manMatrix = [
  [0,0,1,1,1,0,0],
  [0,0,1,1,1,0,0],
  [0,0,0,1,0,0,0],
  [0,1,1,1,1,1,0],
  [0,0,1,1,1,0,0],
  [0,0,1,1,1,0,0],
  [0,0,1,1,1,0,0],
  [0,0,1,0,1,0,0],
  [0,0,1,0,1,0,0],
  [0,0,1,0,1,0,0],
  [0,1,1,0,1,1,0]
];

function buildDotSvg(matrix) {
  var cols = matrix[0].length, rows = matrix.length;
  var svg = '<svg viewBox="0 0 ' + cols + ' ' + rows + '">';
  for (var r = 0; r < rows; r++) {
    for (var c = 0; c < cols; c++) {
      var lit = matrix[r][c] === 1;
      svg += '<circle class="dot' + (lit ? ' lit' : '') + '" cx="' + (c + 0.5) + '" cy="' + (r + 0.5) + '" r="0.42"/>';
    }
  }
  svg += '</svg>';
  return svg;
}
document.getElementById('pRed').innerHTML = buildDotSvg(manMatrix);
document.getElementById('pGreen').innerHTML = buildDotSvg(manMatrix);

function tfetch(url) {
  var c = new AbortController();
  var t = setTimeout(function(){ c.abort(); }, 2000);
  return fetch(url, {signal: c.signal, cache: 'no-store'}).finally(function(){ clearTimeout(t); });
}

function act(url) {
  tfetch(url).then(function(){ poll(true); }).catch(function(){});
}

function bulb(t) {
  if (manual) act('/toggle?t=' + t);
}

function onVolInput(v) {
  volTouched = true;
  document.getElementById('volLabel').innerText = 'Sound: ' + v + '%';
  if (volDebounce) clearTimeout(volDebounce);
  volDebounce = setTimeout(function() {
    act('/setVolume?v=' + v);
  }, 150);
}

function setLampClass(id, on) {
  var el = document.getElementById(id);
  var base = el.className.split(' ')[0] + ' ' + el.className.split(' ')[1]; // keep first two classes (type + colour)
  el.className = base + (on ? ' on' : '');
  var b = document.getElementById('b_' + id);
  if (b) b.className = 'tgl' + (on ? ' active' : '');
}

function setWaitPanel(on) {
  document.getElementById('pWait').className = 'wait-panel' + (on ? ' on' : '');
  var b = document.getElementById('b_pWait');
  if (b) b.className = 'tgl' + (on ? ' active' : '');
}

function render(d) {
  manual = (d.m == 1);
  document.getElementById('modeTxt').innerText = manual ? "MANUAL" : "AUTO";
  document.getElementById('modeTxt').style.color = manual ? "#e67e22" : "#2ecc71";
  document.getElementById('manBox').style.display = manual ? "block" : "none";
  document.getElementById('cycBtn').style.display = manual ? "none" : "block";
  document.getElementById('lights').className = 'flex-container' + (manual ? ' manual' : '');

  setLampClass('vRed',   d.vR);
  setLampClass('vAmber', d.vA);
  setLampClass('vGreen', d.vG);
  setLampClass('pRed',   d.pR);
  setLampClass('pGreen', d.pG);
  setWaitPanel(d.pW);

  if (!volTouched) {
    document.getElementById('volSlider').value = d.vol;
    document.getElementById('volLabel').innerText = 'Sound: ' + d.vol + '%';
  }
}

function poll(once) {
  if (busy) return;
  busy = true;
  tfetch('/status').then(function(r){ return r.json(); }).then(function(d){
    render(d);
    document.getElementById('conn').className = '';
    document.getElementById('conn').innerHTML = '&#9679; connected';
  }).catch(function(){
    document.getElementById('conn').className = 'bad';
    document.getElementById('conn').innerHTML = '&#9679; reconnecting...';
  }).finally(function(){
    busy = false;
    if (!once) setTimeout(poll, 250);
  });
}
poll();
</script>
</body>
</html>
)rawliteral";

void sendNoCache() {
  server.sendHeader("Cache-Control", "no-store");
}

void handleRoot() {
  sendNoCache();
  server.send_P(200, "text/html", HTML_PAGE);
}

void handleStatus() {
  char json[160];
  snprintf(json, sizeof(json),
    "{\"m\":%d,\"vR\":%d,\"vA\":%d,\"vG\":%d,\"pR\":%d,\"pG\":%d,\"pW\":%d,\"vol\":%d}",
    currentMode, stateVehRed, stateVehAmber, stateVehGreen, statePedRed, statePedGreen, statePedWait, audioVolume
  );
  sendNoCache();
  server.send(200, "application/json", json);
}

void handleToggleMode() {
  currentMode = (currentMode == 0) ? 1 : 0;
  if (currentMode == 0) currentState = STATE_IDLE;
  syncSystemState();
  server.send(200, "text/plain", "OK");
}

void handleTriggerCycle() {
  requestCrossing();
  server.send(200, "text/plain", "OK");
}

void handleToggleBulb() {
  if (currentMode == 1 && server.hasArg("t")) {
    String t = server.arg("t");
    if (t == "vRed") stateVehRed = !stateVehRed;
    else if (t == "vAmber") stateVehAmber = !stateVehAmber;
    else if (t == "vGreen") stateVehGreen = !stateVehGreen;
    else if (t == "pRed") statePedRed = !statePedRed;
    else if (t == "pGreen") statePedGreen = !statePedGreen;
    else if (t == "pWait") statePedWait = !statePedWait;
    syncSystemState();
  }
  server.send(200, "text/plain", "OK");
}

void handleSetVolume() {
  if (server.hasArg("v")) {
    int v = server.arg("v").toInt();
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    audioVolume = v;
  }
  server.send(200, "text/plain", "OK");
}

// Any unknown URL (phone connectivity checks etc.) -> redirect to the portal page.
void handleNotFound() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void runAutoSequence(unsigned long now) {
  bool flashOn = ((now / FLASH_HALF_PERIOD) % 2) == 0;

  switch (currentState) {
    case STATE_IDLE:
      stateVehRed = false; stateVehAmber = false; stateVehGreen = true;
      statePedRed = true;  statePedGreen = false; statePedWait = false;
      break;

    case STATE_WAITING:
      stateVehRed = false; stateVehAmber = false; stateVehGreen = true;
      statePedRed = true;  statePedGreen = false; statePedWait = true;
      if (!hasCycled || (now - lastCycleEnd >= T_MIN_VEH_GREEN)) {
        currentState = STATE_VEH_AMBER; stateTimer = now;
      }
      break;

    case STATE_VEH_AMBER:
      stateVehRed = false; stateVehAmber = true;  stateVehGreen = false;
      statePedRed = true;  statePedGreen = false; statePedWait = true;
      if (now - stateTimer >= T_VEH_AMBER) { currentState = STATE_ALL_RED; stateTimer = now; }
      break;

    case STATE_ALL_RED:
      stateVehRed = true;  stateVehAmber = false; stateVehGreen = false;
      statePedRed = true;  statePedGreen = false; statePedWait = true;
      if (now - stateTimer >= T_ALL_RED) { currentState = STATE_GREEN_MAN; stateTimer = now; }
      break;

    case STATE_GREEN_MAN:
      stateVehRed = true;  stateVehAmber = false; stateVehGreen = false;
      statePedRed = false; statePedGreen = true;  statePedWait = false;
      if (now - stateTimer >= T_GREEN_MAN) { currentState = STATE_FLASHING; stateTimer = now; }
      break;

    case STATE_FLASHING:
      stateVehRed = false; stateVehAmber = flashOn; stateVehGreen = false;
      statePedRed = false; statePedGreen = flashOn; statePedWait = false;
      if (now - stateTimer >= T_FLASHING_CLEAR) {
        currentState = STATE_IDLE;
        lastCycleEnd = now;
        hasCycled = true;
      }
      break;
  }
}
#endif

void setup() {
  Serial.begin(115200);

  pinMode(RELAY_1, OUTPUT); setRelay(RELAY_1, false);
  pinMode(RELAY_2, OUTPUT); setRelay(RELAY_2, false);
  pinMode(RELAY_3, OUTPUT); setRelay(RELAY_3, false);
  pinMode(RELAY_4, OUTPUT); setRelay(RELAY_4, false);

  #if BOARD_ROLE == UNIT_BUTTON
    pinMode(INPUT_BUTTON_PIN, INPUT_PULLUP);
    delay(20); // let the input settle before we sample it as "idle"
    buttonIdleState = digitalRead(INPUT_BUTTON_PIN);

    WiFi.mode(WIFI_AP_STA);
    WiFi.setSleep(false);
    WiFi.softAP(AP_SSID, strlen(AP_PASSWORD) >= 8 ? AP_PASSWORD : NULL, WIFI_CHANNEL, 0, 4);
    delay(100);
  #else
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
  #endif

  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return;
  }

  #if BOARD_ROLE == UNIT_BUTTON
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, broadcastAddress, 6);
    peerInfo.channel = WIFI_CHANNEL;
    peerInfo.encrypt = false;
    esp_now_add_peer(&peerInfo);

    dnsServer.start(53, "*", WiFi.softAPIP());

    server.on("/", handleRoot);
    server.on("/status", handleStatus);
    server.on("/toggleMode", handleToggleMode);
    server.on("/triggerCycle", handleTriggerCycle);
    server.on("/toggle", handleToggleBulb);
    server.on("/setVolume", handleSetVolume);
    server.onNotFound(handleNotFound);
    server.begin();

    setupAudio();
  #else
    esp_now_register_recv_cb(OnDataRecv);
  #endif

  applyLocalRelays();
}

void loop() {
  unsigned long now = millis();

  #if BOARD_ROLE == UNIT_BUTTON
    dnsServer.processNextRequest();
    server.handleClient();

    // Non-blocking debounce, polarity-agnostic:
    // any stable change away from buttonIdleState counts as a press.
    static bool lastReading = buttonIdleState;
    static bool stableState = buttonIdleState;
    static unsigned long lastChange = 0;
    bool reading = digitalRead(INPUT_BUTTON_PIN);
    if (reading != lastReading) { lastChange = now; lastReading = reading; }
    if ((now - lastChange) > 30 && reading != stableState) {
      stableState = reading;
      if (stableState != buttonIdleState) requestCrossing();
    }

    if (currentMode == 0) {
      runAutoSequence(now);
    }

    static unsigned long lastSync = 0;
    if (now - lastSync >= 100) {
      syncSystemState();
      lastSync = now;
    }

    audioTask(now);
  #endif
} 