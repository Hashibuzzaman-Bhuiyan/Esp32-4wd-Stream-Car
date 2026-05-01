/*
 * ============================================================
 *  ESP32-CAM Robot Car Controller
 *  L298N Motor Driver + Camera Stream + Web Control Portal
 * ============================================================
 *
 *  WIRING (ESP32-CAM AI-Thinker):
 *  ┌─────────────────────────────────────────────┐
 *  │  L298N Pin   →   ESP32-CAM GPIO             │
 *  │  IN1         →   GPIO 12  (Left  Forward)   │
 *  │  IN2         →   GPIO 13  (Left  Backward)  │
 *  │  IN3         →   GPIO 14  (Right Forward)   │
 *  │  IN4         →   GPIO 15  (Right Backward)  │
 *  │  GND         →   GND                        │
 *  │  VCC (logic) →   5V                 │
 *  └─────────────────────────────────────────────┘
 *
 *  WiFi Mode: Access Point (AP)
 *  SSID     : ESP32-CAM-Robot
 *  Password : 12345678
 *  Portal   : http://192.168.4.1
 *
 *  OR change to Station (STA) mode below and set your
 *  home WiFi credentials. The IP will be printed to Serial.
 *
 *  Board    : AI Thinker ESP32-CAM
 *  Partition: Huge APP (3MB No OTA/1MB SPIFFS)
 *  Upload   : Use FTDI adapter; GPIO0 → GND while flashing
 * ============================================================
 */

#include "esp_camera.h"
#include <WiFi.h>
#include "esp_http_server.h"

// ─── WiFi Configuration ───────────────────────────────────────
// Enter your HOME WiFi name and password here:
const char* STA_SSID     = "YOUR_WIFI_NAME";      // <-- change this
const char* STA_PASSWORD = "YOUR_WIFI_PASSWORD";   // <-- change this

// ─── Camera Pin Map (AI-Thinker ESP32-CAM) ───────────────────
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// ─── Motor Pins (L298N) ───────────────────────────────────────
//  Left  motors  →  IN1 / IN2
//  Right motors  →  IN3 / IN4
#define MOTOR_L_FWD  12   // IN1
#define MOTOR_L_BWD  13   // IN2
#define MOTOR_R_FWD  14   // IN3
#define MOTOR_R_BWD  15   // IN4

// ─── Globals ─────────────────────────────────────────────────
httpd_handle_t stream_httpd = NULL;
httpd_handle_t control_httpd = NULL;

String currentAction = "STOP";

// ─── Motor Control Functions ──────────────────────────────────
void motorsStop() {
  digitalWrite(MOTOR_L_FWD, LOW);
  digitalWrite(MOTOR_L_BWD, LOW);
  digitalWrite(MOTOR_R_FWD, LOW);
  digitalWrite(MOTOR_R_BWD, LOW);
  currentAction = "STOP";
}

void motorsForward() {
  digitalWrite(MOTOR_L_FWD, HIGH);
  digitalWrite(MOTOR_L_BWD, LOW);
  digitalWrite(MOTOR_R_FWD, HIGH);
  digitalWrite(MOTOR_R_BWD, LOW);
  currentAction = "FORWARD";
}

void motorsBackward() {
  digitalWrite(MOTOR_L_FWD, LOW);
  digitalWrite(MOTOR_L_BWD, HIGH);
  digitalWrite(MOTOR_R_FWD, LOW);
  digitalWrite(MOTOR_R_BWD, HIGH);
  currentAction = "BACKWARD";
}

void motorsTurnLeft() {
  // Pivot: right motors forward, left motors backward
  digitalWrite(MOTOR_L_FWD, LOW);
  digitalWrite(MOTOR_L_BWD, HIGH);
  digitalWrite(MOTOR_R_FWD, HIGH);
  digitalWrite(MOTOR_R_BWD, LOW);
  currentAction = "LEFT";
}

void motorsTurnRight() {
  // Pivot: left motors forward, right motors backward
  digitalWrite(MOTOR_L_FWD, HIGH);
  digitalWrite(MOTOR_L_BWD, LOW);
  digitalWrite(MOTOR_R_FWD, LOW);
  digitalWrite(MOTOR_R_BWD, HIGH);
  currentAction = "RIGHT";
}

// ─── MJPEG Stream Handler ─────────────────────────────────────
#define PART_BOUNDARY "123456789000000000000987654321"
static const char* STREAM_CONTENT_TYPE =
  "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char* STREAM_BOUNDARY = "\r\n--" PART_BOUNDARY "\r\n";
static const char* STREAM_PART =
  "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

esp_err_t stream_handler(httpd_req_t* req) {
  camera_fb_t* fb = NULL;
  esp_err_t res = ESP_OK;
  char part_buf[64];

  res = httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
  if (res != ESP_OK) return res;

  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

  while (true) {
    fb = esp_camera_fb_get();
    if (!fb) {
      Serial.println("[STREAM] Camera capture failed");
      res = ESP_FAIL;
      break;
    }

    if (fb->format != PIXFORMAT_JPEG) {
      Serial.println("[STREAM] Non-JPEG frame, skipping");
      esp_camera_fb_return(fb);
      continue;
    }

    size_t hlen = snprintf(part_buf, sizeof(part_buf),
                           STREAM_PART, fb->len);

    res = httpd_resp_send_chunk(req, STREAM_BOUNDARY,
                                strlen(STREAM_BOUNDARY));
    if (res == ESP_OK)
      res = httpd_resp_send_chunk(req, part_buf, hlen);
    if (res == ESP_OK)
      res = httpd_resp_send_chunk(req, (const char*)fb->buf, fb->len);

    esp_camera_fb_return(fb);

    if (res != ESP_OK) break;
  }
  return res;
}

// ─── Control Page HTML ────────────────────────────────────────
static const char* CONTROL_HTML = R"rawhtml(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
<title>ESP32-CAM Robot</title>
<style>
  @import url('https://fonts.googleapis.com/css2?family=Share+Tech+Mono&family=Orbitron:wght@400;700;900&display=swap');

  :root {
    --bg:        #0a0c10;
    --surface:   #111520;
    --border:    #1e2a3a;
    --accent:    #00d4ff;
    --accent2:   #ff6b35;
    --green:     #00ff88;
    --text:      #c8d8e8;
    --dim:       #4a6075;
    --btn-bg:    #141e2c;
    --btn-hover: #1a2d45;
    --btn-act:   #0d3355;
  }

  * { margin:0; padding:0; box-sizing:border-box; -webkit-tap-highlight-color:transparent; touch-action:none; }
  html, body { width:100%; height:100%; background:var(--bg); color:var(--text);
    font-family:'Share Tech Mono', monospace; overflow-x:hidden; }

  .layout {
    display:grid;
    grid-template-rows: auto 1fr auto;
    min-height:100vh;
    padding:12px;
    gap:12px;
    max-width:900px;
    margin:0 auto;
  }

  header {
    display:flex;
    align-items:center;
    justify-content:space-between;
    padding:10px 16px;
    border:1px solid var(--border);
    border-radius:8px;
    background:var(--surface);
    position:relative;
    overflow:hidden;
  }
  header::before {
    content:'';
    position:absolute; inset:0;
    background: linear-gradient(90deg, transparent 0%, rgba(0,212,255,.04) 50%, transparent 100%);
    animation: scan 3s ease-in-out infinite;
  }
  @keyframes scan { 0%,100%{transform:translateX(-100%)} 50%{transform:translateX(100%)} }

  .logo {
    font-family:'Orbitron', sans-serif;
    font-weight:900;
    font-size:1.1rem;
    color:var(--accent);
    letter-spacing:3px;
  }
  .logo span { color:var(--accent2); }

  .status-bar { display:flex; gap:16px; align-items:center; font-size:0.7rem; }
  .status-dot {
    width:8px; height:8px; border-radius:50%;
    background:var(--green); box-shadow:0 0 8px var(--green);
    animation:blink 1.5s ease-in-out infinite;
  }
  @keyframes blink { 0%,100%{opacity:1} 50%{opacity:.3} }

  .main { display:grid; grid-template-columns:1fr; gap:12px; }
  @media(min-width:600px) { .main { grid-template-columns:1fr 1fr; } }

  /* ── Camera ── */
  .cam-panel {
    border:1px solid var(--border); border-radius:8px;
    background:var(--surface); overflow:hidden; position:relative;
  }
  .cam-panel::after {
    content:''; position:absolute; inset:0; pointer-events:none;
    background: repeating-linear-gradient(0deg, transparent, transparent 2px,
                rgba(0,0,0,.05) 2px, rgba(0,0,0,.05) 4px);
  }
  .cam-label {
    padding:6px 12px; font-size:0.65rem; letter-spacing:2px; color:var(--dim);
    border-bottom:1px solid var(--border); text-transform:uppercase;
    display:flex; justify-content:space-between; align-items:center;
  }
  .cam-label .rec { color:var(--accent2); animation:blink 1s ease-in-out infinite; }
  #stream { width:100%; display:block; background:#000; min-height:200px; object-fit:contain; }

  /* ── Controls panel ── */
  .ctrl-panel {
    border:1px solid var(--border); border-radius:8px;
    background:var(--surface); padding:16px;
    display:flex; flex-direction:column; gap:16px;
  }
  .ctrl-label {
    font-size:0.65rem; letter-spacing:2px; color:var(--dim);
    text-transform:uppercase; padding-bottom:8px; border-bottom:1px solid var(--border);
  }

  /* ── D-pad ── */
  .dpad {
    display:grid;
    grid-template-columns: 1fr 1fr 1fr;
    grid-template-rows: 1fr 1fr 1fr;
    gap:8px;
    width:216px; height:216px;
    margin:0 auto;
  }

  .btn {
    border:1px solid var(--border);
    border-radius:6px;
    background:var(--btn-bg);
    color:var(--text);
    font-family:'Share Tech Mono', monospace;
    font-size:1.3rem;
    cursor:pointer;
    display:flex; align-items:center; justify-content:center;
    user-select:none; -webkit-user-select:none;
    /* No CSS transition on transform so press feels instant */
    transition: background .1s, border-color .1s, box-shadow .1s;
    position:relative; overflow:hidden;
    /* Prevent browser from swallowing touch events as scroll */
    touch-action: none;
  }
  .btn:hover { background:var(--btn-hover); border-color:var(--accent); box-shadow:0 0 12px rgba(0,212,255,.2); }

  /* .pressed is toggled by JS – applies to touch AND keyboard */
  .btn.pressed {
    background:var(--btn-act) !important;
    border-color:var(--accent) !important;
    box-shadow:0 0 22px rgba(0,212,255,.45) !important;
    transform:scale(.94);
  }

  .btn-fwd   { grid-column:2; grid-row:1; }
  .btn-left  { grid-column:1; grid-row:2; }
  .btn-stop  { grid-column:2; grid-row:2; background:#1a0a0a; border-color:#3a1010; }
  .btn-stop:hover  { border-color:var(--accent2); box-shadow:0 0 12px rgba(255,107,53,.3); }
  .btn-stop.pressed { background:#2a0808 !important; border-color:var(--accent2) !important; box-shadow:0 0 22px rgba(255,107,53,.5) !important; }
  .btn-right { grid-column:3; grid-row:2; }
  .btn-bwd   { grid-column:2; grid-row:3; }

  /* ── Action display ── */
  .action-display {
    background:#050a0f; border:1px solid var(--border); border-radius:6px;
    padding:10px 14px; font-family:'Orbitron', sans-serif; font-size:0.8rem;
    display:flex; justify-content:space-between; align-items:center;
  }
  .action-display .lbl { color:var(--dim); font-size:0.6rem; letter-spacing:2px; }
  #action-text { font-weight:700; letter-spacing:3px; transition:color .15s; color:var(--accent2); }
  #action-text.moving { color:var(--accent); }

  /* ── Keyboard hints ── */
  .key-hint { font-size:0.62rem; color:var(--dim); display:flex; flex-wrap:wrap; gap:6px; line-height:1.9; }
  .key {
    display:inline-block;
    background:#0d1520; border:1px solid var(--border); border-radius:3px;
    padding:1px 6px; color:var(--accent); font-size:0.65rem;
    font-family:'Share Tech Mono', monospace;
  }
  /* keyboard key lit up when pressed */
  .key.lit { background:var(--btn-act); border-color:var(--accent); color:#fff; box-shadow:0 0 8px rgba(0,212,255,.4); }

  footer { text-align:center; font-size:0.6rem; color:var(--dim); padding:4px; letter-spacing:2px; }
</style>
</head>
<body>
<div class="layout">

  <header>
    <div class="logo">ESP32<span>·</span>CAM <span>ROBOT</span></div>
    <div class="status-bar">
      <div class="status-dot"></div>
      <span style="color:var(--green)">ONLINE</span>
    </div>
  </header>

  <div class="main">

    <!-- Camera Stream -->
    <div class="cam-panel">
      <div class="cam-label">
        <span>◈ LIVE FEED</span>
        <span class="rec">● REC</span>
      </div>
      <img id="stream" src="/stream" alt="Camera Stream">
    </div>

    <!-- Controls -->
    <div class="ctrl-panel">
      <div class="ctrl-label">◈ Motion Control</div>

      <div class="dpad">
        <button class="btn btn-fwd"  id="btn-forward" >▲</button>
        <button class="btn btn-left" id="btn-left"    >◀</button>
        <button class="btn btn-stop" id="btn-stop"    >■</button>
        <button class="btn btn-right"id="btn-right"   >▶</button>
        <button class="btn btn-bwd"  id="btn-backward">▼</button>
      </div>

      <div class="action-display">
        <div class="lbl">CURRENT ACTION</div>
        <div id="action-text">STOP</div>
      </div>

      <!-- Keyboard visual hints (keys light up when pressed) -->
      <div class="key-hint">
        <span><span class="key" id="key-w">W</span> / <span class="key" id="key-up">↑</span> Forward</span>
        <span><span class="key" id="key-s">S</span> / <span class="key" id="key-dn">↓</span> Backward</span>
        <span><span class="key" id="key-a">A</span> / <span class="key" id="key-lt">←</span> Left</span>
        <span><span class="key" id="key-d">D</span> / <span class="key" id="key-rt">→</span> Right</span>
        <span><span class="key" id="key-sp">SPACE</span> Stop</span>
      </div>
    </div>
  </div>

  <footer>ESP32-CAM ROBOT CONTROLLER &nbsp;·&nbsp; AI-THINKER &nbsp;·&nbsp; L298N DRIVER</footer>
</div>

<script>
// ═══════════════════════════════════════════════════════════
//  INPUT ENGINE
//  Rules:
//  • Touchstart / mousedown  → send command, mark pressed
//  • Touchend / touchcancel / mouseup / mouseleave → send stop, clear pressed
//  • Keyboard keydown (first press, NOT repeat) → send command
//  • Keyboard keyup  → send stop  (unless another key still held)
//  • Multiple simultaneous keys: last pressed wins; releasing
//    one while another is held re-sends that other command.
// ═══════════════════════════════════════════════════════════

const actionEl = document.getElementById('action-text');

// Map button-element-id → command string
const BTN_CMD = {
  'btn-forward' : 'forward',
  'btn-backward': 'backward',
  'btn-left'    : 'left',
  'btn-right'   : 'right',
  'btn-stop'    : 'stop',
};

// Map keyboard key (lowercased) → command string
const KEY_CMD = {
  'w'          : 'forward',
  'arrowup'    : 'forward',
  's'          : 'backward',
  'arrowdown'  : 'backward',
  'a'          : 'left',
  'arrowleft'  : 'left',
  'd'          : 'right',
  'arrowright' : 'right',
  ' '          : 'stop',
};

// Map command → button element (for visual feedback)
const CMD_BTN = {
  'forward' : document.getElementById('btn-forward'),
  'backward': document.getElementById('btn-backward'),
  'left'    : document.getElementById('btn-left'),
  'right'   : document.getElementById('btn-right'),
  'stop'    : document.getElementById('btn-stop'),
};

// Map key id → keyboard hint elements that light up
const KEY_HINT_IDS = {
  'w': ['key-w'], 'arrowup': ['key-up'],
  's': ['key-s'], 'arrowdown': ['key-dn'],
  'a': ['key-a'], 'arrowleft': ['key-lt'],
  'd': ['key-d'], 'arrowright': ['key-rt'],
  ' ': ['key-sp'],
};

// Track which keyboard keys are currently held (Set of key strings)
const heldKeys = new Set();
// Track whether a button is being touched/mouse-held
let btnHeld = false;
// Debounce: avoid spamming fetch if command hasn't changed
let lastSentCmd = '';

// ── Send command to ESP32 ──────────────────────────────────
function sendCmd(cmd) {
  if (cmd === lastSentCmd) return;
  lastSentCmd = cmd;
  fetch('/action?cmd=' + cmd).catch(() => {});
  updateUI(cmd);
}

// ── Update UI (action label + button glow) ─────────────────
function updateUI(cmd) {
  actionEl.textContent = cmd.toUpperCase();
  actionEl.className   = (cmd === 'stop') ? '' : 'moving';

  Object.entries(CMD_BTN).forEach(([c, el]) => {
    if (el) el.classList.toggle('pressed', c === cmd);
  });
}

// ── Determine effective command from held keys ─────────────
//    Returns last pressed key's command, or 'stop' if none.
function resolveKeyCmd() {
  // Iterate from end of heldKeys (last added = last pressed)
  let last = 'stop';
  heldKeys.forEach(k => { last = KEY_CMD[k]; });
  return last;
}

// ═══════════════════════════════════════════
//  TOUCH EVENTS  (passive:false so we can
//  call preventDefault and block scrolling)
// ═══════════════════════════════════════════
Object.entries(BTN_CMD).forEach(([id, cmd]) => {
  const el = document.getElementById(id);
  if (!el) return;

  // ── Pointer-down: start moving ──
  el.addEventListener('touchstart', function(ev) {
    ev.preventDefault();          // stop page scroll / zoom
    btnHeld = true;
    sendCmd(cmd);
  }, { passive: false });

  // ── Pointer-up: stop ──
  el.addEventListener('touchend', function(ev) {
    ev.preventDefault();
    btnHeld = false;
    // Only stop if no keyboard key is also held
    if (heldKeys.size === 0) sendCmd('stop');
    else sendCmd(resolveKeyCmd());
  }, { passive: false });

  // ── Finger cancelled (e.g. incoming call) ──
  el.addEventListener('touchcancel', function(ev) {
    ev.preventDefault();
    btnHeld = false;
    if (heldKeys.size === 0) sendCmd('stop');
    else sendCmd(resolveKeyCmd());
  }, { passive: false });

  // ── Mouse support (laptop / desktop) ──
  el.addEventListener('mousedown', function(ev) {
    ev.preventDefault();
    btnHeld = true;
    sendCmd(cmd);
  });
});

// Mouse-up and mouse-leave anywhere → release
// (handles case where cursor slides off button while held)
document.addEventListener('mouseup', () => {
  if (!btnHeld) return;
  btnHeld = false;
  if (heldKeys.size === 0) sendCmd('stop');
  else sendCmd(resolveKeyCmd());
});

// ═══════════════════════════════════════════
//  KEYBOARD EVENTS
// ═══════════════════════════════════════════
document.addEventListener('keydown', function(ev) {
  const key = ev.key.toLowerCase();
  if (!(key in KEY_CMD)) return;
  ev.preventDefault();

  if (heldKeys.has(key)) return;   // ignore key-repeat events
  heldKeys.add(key);

  // Light up keyboard hint
  (KEY_HINT_IDS[key] || []).forEach(hid => {
    const h = document.getElementById(hid);
    if (h) h.classList.add('lit');
  });

  sendCmd(KEY_CMD[key]);
});

document.addEventListener('keyup', function(ev) {
  const key = ev.key.toLowerCase();
  if (!(key in KEY_CMD)) return;
  ev.preventDefault();

  heldKeys.delete(key);

  // Dim keyboard hint
  (KEY_HINT_IDS[key] || []).forEach(hid => {
    const h = document.getElementById(hid);
    if (h) h.classList.remove('lit');
  });

  if (heldKeys.size > 0) {
    sendCmd(resolveKeyCmd());  // fall back to still-held key
  } else if (!btnHeld) {
    sendCmd('stop');
  }
});

// ── Safety net: if window loses focus, stop the robot ──────
window.addEventListener('blur', () => {
  heldKeys.clear();
  btnHeld = false;
  sendCmd('stop');
  // Clear all key hint lights
  document.querySelectorAll('.key').forEach(k => k.classList.remove('lit'));
  updateUI('stop');
});
</script>
</body>
</html>
)rawhtml";

// ─── HTTP Handler: Control Page ───────────────────────────────
esp_err_t index_handler(httpd_req_t* req) {
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_send(req, CONTROL_HTML, strlen(CONTROL_HTML));
  return ESP_OK;
}

// ─── HTTP Handler: Action Commands ───────────────────────────
esp_err_t action_handler(httpd_req_t* req) {
  char buf[60];
  char cmd[20] = "";

  // Parse query string for ?cmd=xxx
  if (httpd_req_get_url_query_str(req, buf, sizeof(buf)) == ESP_OK) {
    httpd_query_key_value(buf, "cmd", cmd, sizeof(cmd));
  }

  Serial.printf("[CMD] %s\n", cmd);

  if      (strcmp(cmd, "forward")  == 0) motorsForward();
  else if (strcmp(cmd, "backward") == 0) motorsBackward();
  else if (strcmp(cmd, "left")     == 0) motorsTurnLeft();
  else if (strcmp(cmd, "right")    == 0) motorsTurnRight();
  else                                    motorsStop();

  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_send(req, "OK", 2);
  return ESP_OK;
}

// ─── Start Servers ────────────────────────────────────────────
void startStreamServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 81;
  config.ctrl_port   = 32768;

  httpd_uri_t stream_uri = {
    .uri       = "/stream",
    .method    = HTTP_GET,
    .handler   = stream_handler,
    .user_ctx  = NULL
  };

  if (httpd_start(&stream_httpd, &config) == ESP_OK) {
    httpd_register_uri_handler(stream_httpd, &stream_uri);
    Serial.println("[HTTP] Stream server started on :81/stream");
  }
}

void startControlServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 80;

  httpd_uri_t index_uri = {
    .uri       = "/",
    .method    = HTTP_GET,
    .handler   = index_handler,
    .user_ctx  = NULL
  };

  httpd_uri_t action_uri = {
    .uri       = "/action",
    .method    = HTTP_GET,
    .handler   = action_handler,
    .user_ctx  = NULL
  };

  if (httpd_start(&control_httpd, &config) == ESP_OK) {
    httpd_register_uri_handler(control_httpd, &index_uri);
    httpd_register_uri_handler(control_httpd, &action_uri);
    Serial.println("[HTTP] Control server started on :80");
  }
}

// ─── Camera Init ─────────────────────────────────────────────
bool initCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;

  if (psramFound()) {
    config.frame_size    = FRAMESIZE_VGA;   // 640×480
    config.jpeg_quality  = 10;              // 0–63, lower = better
    config.fb_count      = 2;
    Serial.println("[CAM] PSRAM found – VGA mode");
  } else {
    config.frame_size    = FRAMESIZE_QVGA;  // 320×240
    config.jpeg_quality  = 12;
    config.fb_count      = 1;
    Serial.println("[CAM] No PSRAM – QVGA mode");
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[CAM] Init failed: 0x%x\n", err);
    return false;
  }

  // ── Fine-tune sensor ──
  sensor_t* s = esp_camera_sensor_get();
  s->set_brightness(s, 0);
  s->set_contrast(s, 0);
  s->set_saturation(s, 0);
  s->set_special_effect(s, 0);   // 0=normal
  s->set_whitebal(s, 1);
  s->set_awb_gain(s, 1);
  s->set_wb_mode(s, 0);
  s->set_exposure_ctrl(s, 1);
  s->set_aec2(s, 0);
  s->set_gain_ctrl(s, 1);
  s->set_agc_gain(s, 0);
  s->set_gainceiling(s, (gainceiling_t)0);
  s->set_bpc(s, 0);
  s->set_wpc(s, 1);
  s->set_raw_gma(s, 1);
  s->set_lenc(s, 1);
  s->set_hmirror(s, 0);
  s->set_vflip(s, 0);
  s->set_dcw(s, 1);
  s->set_colorbar(s, 0);

  Serial.println("[CAM] Initialized OK");
  return true;
}

// ─── Setup ───────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.println("\n\n[BOOT] ESP32-CAM Robot Starting...");

  // Motor pins
  pinMode(MOTOR_L_FWD, OUTPUT);
  pinMode(MOTOR_L_BWD, OUTPUT);
  pinMode(MOTOR_R_FWD, OUTPUT);
  pinMode(MOTOR_R_BWD, OUTPUT);
  motorsStop();
  Serial.println("[MOTOR] Pins configured");

  // Camera
  if (!initCamera()) {
    Serial.println("[ERROR] Camera init failed! Halting.");
    while (true) delay(1000);
  }

  // WiFi – connect to home network
  WiFi.begin(STA_SSID, STA_PASSWORD);
  Serial.printf("[WIFI] Connecting to \"%s\"", STA_SSID);
  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 40) {
    delay(500);
    Serial.print(".");
    retries++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WIFI] Connected!");
    Serial.printf("[WIFI] Portal : http://%s\n",    WiFi.localIP().toString().c_str());
    Serial.printf("[WIFI] Stream : http://%s:81/stream\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[WIFI] FAILED – check SSID/password, then reset.");
  }

  startControlServer();
  startStreamServer();

  Serial.println("[BOOT] Ready! Open the portal in your browser.");
}

// ─── Loop ────────────────────────────────────────────────────
void loop() {
  // All work is done by HTTP server tasks.
  // Watchdog-friendly idle delay.
  delay(10);
}
