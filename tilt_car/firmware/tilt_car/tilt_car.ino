// =====================================================================
//  Tilt Car — car firmware v1  (Phase 7 of BUILD_GUIDE.md)
//
//  Board : "AI Thinker ESP32-CAM", Partition Scheme = Minimal SPIFFS (OTA)
//          flash.sh sets this; the FIRST upload must be over USB (MB) because
//          it also writes the OTA-capable partition table.
//
//  Drive it:
//     iPhone/Mac -> join Wi-Fi "TiltCar" (tiltcar123) -> http://192.168.4.1
//     The page has live video + an on-screen joystick (browser tilt needs
//     HTTPS, so real tilt control comes with the native iPhone app).
//
//  Update mode: normally the car runs ONLY its TiltCar network (lowest latency
//  for driving). Tap "Update mode" on the page and it also joins your home
//  Wi-Fi as http://tiltcar.local until the next restart, so the Mac can update
//  it without leaving the internet. Update mode survives the restart after an
//  OTA update (so the Mac sees the new version and you can update again), and
//  ends when you switch the car off, tap "Leave update mode", or home Wi-Fi
//  isn't found within 30 s.
//  Home Wi-Fi name/password are saved once from the page into the ESP32's flash
//  (NVS), never in this code.
//
//  Interfaces (also what the iPhone app will use):
//     ws://192.168.4.1/ws      text "L R"   L,R = -100..100 (% of full speed)
//                              send every 50 ms while driving; "0 0" to stop
//     GET  /drive?l=50&r=50    same thing, one shot (curl testing)
//     GET  /status             JSON (fw version, resets, fps, motors…)
//     GET  /control?size=qvga|cif|vga&quality=10..40&min=0..200
//     GET  :81/stream          MJPEG video
//     POST /update             new firmware .bin  (flash.sh <sketch> ota)
//     POST /updatemode         join home Wi-Fi until restart (tiltcar.local)
//     POST /wifi               save home Wi-Fi: form body ssid=..&pass=..
//
//  Safety:
//     * FAILSAFE: motors stop if no command arrives for 300 ms
//       (phone locked, app closed, Wi-Fi lost, out of range…)
//     * Speed changes are slew-limited -> no current spikes -> no brownouts
//     * OTA rollback: a new firmware must bring Wi-Fi + web server up and
//       run 10 s before it's marked good. If it crashes or hangs first, the
//       board boots the previous firmware again. So after an OTA update,
//       leave the car powered for ~15 s before switching it off.
// =====================================================================
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include <Update.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include "lwip/sockets.h"
#include "esp_wifi.h"

#if __has_include("build_id.h")
#include "build_id.h"                   // written by flash.sh on every build
static const char FW_VERSION[] = FW_BUILD_ID;
#else
static const char FW_VERSION[] = __DATE__ " " __TIME__;
#endif

// ---------------- settings ----------------
const char *AP_SSID = "TiltCar";
const char *AP_PASS = "tiltcar123";
static volatile wifi_power_t tx_power = WIFI_POWER_13dBm;   // live-tunable via /control?tx=
static int ap_channel = 1;                 // picked at boot: quietest of 1/6/11
const uint32_t FAILSAFE_MS = 300;
const int SLEW_PER_TICK = 25;         // duty change per 10 ms -> 0..full in ~100 ms
const bool INVERT_L = false, INVERT_R = false;   // flip a motor in software instead of swapping wires
static volatile int min_duty = 70;    // duty where the wheels just start to turn (tune via /control?min=)

// ---------------- pins ----------------
const int PIN_L1 = 12, PIN_L2 = 13;   // left motor  -> DRV8833 IN1/IN2 (IO12 must be LOW at boot)
const int PIN_R1 = 14, PIN_R2 = 15;   // right motor -> DRV8833 IN3/IN4
const int PIN_LED = 4;                // flash LED
// AI Thinker camera
#define PWDN_GPIO_NUM 32
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM 0
#define SIOD_GPIO_NUM 26
#define SIOC_GPIO_NUM 27
#define Y9_GPIO_NUM 35
#define Y8_GPIO_NUM 34
#define Y7_GPIO_NUM 39
#define Y6_GPIO_NUM 36
#define Y5_GPIO_NUM 21
#define Y4_GPIO_NUM 19
#define Y3_GPIO_NUM 18
#define Y2_GPIO_NUM 5
#define VSYNC_GPIO_NUM 25
#define HREF_GPIO_NUM 23
#define PCLK_GPIO_NUM 22

// ---------------- state ----------------
static volatile int target_l = 0, target_r = 0;    // -100..100 from the phone
static volatile uint32_t last_cmd_ms = 0;
static volatile int duty_l = 0, duty_r = 0;        // what the motors get now, -255..255
static volatile bool ota_active = false;
static uint32_t reboot_at = 0;
static bool camera_ok = false, servers_ok = false;
static bool pending_verify = false, fw_confirmed = false, rolled_back = false;
static String home_ssid, home_pass;
static volatile bool sta_request = false;  // page asked for update mode
static volatile bool sta_off_request = false;
RTC_NOINIT_ATTR static uint32_t update_mode_magic;   // survives software restarts, not power-off
const uint32_t UPDATE_MODE_MAGIC = 0x55AA7731;
static bool sta_enabled = false;           // update mode on (joining / joined home Wi-Fi)
static bool sta_announced = false;
static uint32_t sta_down_since = 0;
const char *MDNS_NAME = "tiltcar";         // -> http://tiltcar.local
const uint32_t STA_GIVE_UP_MS = 30000;

RTC_NOINIT_ATTR static uint32_t boot_count;
static esp_reset_reason_t reset_reason;

static volatile uint32_t frames_total = 0;
static volatile int stream_clients = 0;
static float stream_fps = 0;
// per-frame timing, summed by the stream task and averaged every 2 s in loop()
static volatile uint32_t acc_grab_us = 0, acc_send_us = 0, acc_bytes = 0, acc_n = 0;
static float avg_grab_ms = 0, avg_send_ms = 0, avg_kb = 0;
static int phone_rssi = 0;

static httpd_handle_t web_httpd = nullptr, stream_httpd = nullptr;

// We confirm a freshly OTA'd firmware ourselves (see loop), instead of the
// core marking it good before setup() even runs.
extern "C" bool verifyRollbackLater() { return true; }

// ---------------- motors ----------------
static void pwmPin(int pin, int ch) {
  digitalWrite(pin, LOW);
  ledcAttachChannel(pin, 20000, 8, ch);   // 20 kHz (silent), 8-bit; channels 4..7 leave timer 0 to the camera
  ledcWrite(pin, 0);
}

// duty -255..255, slow-decay drive (one input HIGH, the other PWM'd)
static void setMotor(int in1, int in2, int d) {
  if (d > 0)      { ledcWrite(in1, 255);     ledcWrite(in2, 255 - d); }
  else if (d < 0) { ledcWrite(in1, 255 + d); ledcWrite(in2, 255); }
  else            { ledcWrite(in1, 0);       ledcWrite(in2, 0); }
}

// -100..100 % -> duty, skipping the dead band below min_duty
static int pctToDuty(int pct) {
  pct = constrain(pct, -100, 100);
  if (pct == 0) return 0;
  int m = min_duty + (255 - min_duty) * abs(pct) / 100;
  return pct > 0 ? m : -m;
}

static int slew(int cur, int tgt) {
  if (tgt > cur + SLEW_PER_TICK) return cur + SLEW_PER_TICK;
  if (tgt < cur - SLEW_PER_TICK) return cur - SLEW_PER_TICK;
  return tgt;
}

static void setTargets(int l, int r) {
  target_l = constrain(l, -100, 100);
  target_r = constrain(r, -100, 100);
  last_cmd_ms = millis();
}

// High-priority 100 Hz loop: failsafe + ramping, independent of Wi-Fi/camera load.
static void motor_task(void *) {
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    int tl = target_l, tr = target_r;
    if (ota_active || millis() - last_cmd_ms > FAILSAFE_MS) tl = tr = 0;
    int dl = slew(duty_l, pctToDuty(INVERT_L ? -tl : tl));
    int dr = slew(duty_r, pctToDuty(INVERT_R ? -tr : tr));
    duty_l = dl; duty_r = dr;
    setMotor(PIN_L1, PIN_L2, dl);
    setMotor(PIN_R1, PIN_R2, dr);
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(10));
  }
}

// ---------------- helpers ----------------
static const char *reason_str(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:  return "POWER_ON";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_SW:       return "SOFTWARE";
    case ESP_RST_PANIC:    return "CRASH";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "WATCHDOG";
    case ESP_RST_EXT:      return "RESET_BUTTON";
    default:               return "OTHER";
  }
}

static const char *size_name(framesize_t f) {
  switch (f) {
    case FRAMESIZE_QQVGA: return "QQVGA 160x120";
    case FRAMESIZE_QVGA:  return "QVGA 320x240";
    case FRAMESIZE_CIF:   return "CIF 400x296";
    case FRAMESIZE_VGA:   return "VGA 640x480";
    default:              return "?";
  }
}

static void blink(int n) {
  for (int i = 0; i < n; i++) { digitalWrite(PIN_LED, HIGH); delay(30); digitalWrite(PIN_LED, LOW); delay(150); }
}

// ---------------- web page ----------------
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<title>TiltCar</title><style>
body{margin:0;background:#111;color:#ddd;font:14px -apple-system,sans-serif;text-align:center;-webkit-user-select:none;user-select:none}
img{width:100%;max-width:640px;display:block;margin:0 auto;background:#222;aspect-ratio:4/3}
#pad{width:220px;height:220px;margin:12px auto;border-radius:50%;background:#222;border:2px solid #444;position:relative;touch-action:none}
#knob{width:70px;height:70px;border-radius:50%;background:#2b6cff;position:absolute;left:75px;top:75px;pointer-events:none}
button{font-size:14px;margin:4px;padding:8px 12px;border-radius:8px;border:0;background:#333;color:#ddd}
#st{font:12px ui-monospace,monospace;white-space:pre;text-align:left;display:inline-block;margin:8px}
</style></head><body>
<img id="v">
<div id="conn">connecting…</div>
<div id="pad"><div id="knob"></div></div>
<div>Max speed <input id="spd" type="range" min="20" max="100" value="60"> <span id="spdv">60</span>%</div>
<div><button onclick="ctl('size=qvga')">QVGA</button><button onclick="ctl('size=cif')">CIF</button><button onclick="ctl('size=vga')">VGA</button><button onclick="ctl('quality=12')">Q12</button><button onclick="ctl('quality=20')">Q20</button></div>
<div>Wi-Fi power <button onclick="ctl('tx=13')">13 dBm</button><button onclick="ctl('tx=17')">17</button><button onclick="ctl('tx=19')">19.5</button></div>
<div id="st"></div>
<div><button id="um" onclick="updateMode()" style="background:#7a4dff;color:#fff">Update mode</button></div>
<div id="home" style="margin:4px;font-size:12px">…</div>
<details style="margin:8px"><summary>Home Wi-Fi settings (for update mode)</summary>
<input id="ssid" placeholder="network name (2.4 GHz)" autocapitalize="off" autocorrect="off">
<input id="pass" type="password" placeholder="password">
<div><button onclick="saveWifi()">Save</button><button onclick="forgetWifi()">Forget</button></div>
</details>
<script>
const host=location.hostname,$=id=>document.getElementById(id);
const v=$('v'),pad=$('pad'),knob=$('knob'),spd=$('spd');
spd.oninput=()=>$('spdv').textContent=spd.value;
function video(){v.src='http://'+host+':81/stream?t='+Date.now();}
v.onerror=()=>setTimeout(video,1000); video();
let ws,jx=0,jy=0,active=false;
function connect(){ws=new WebSocket('ws://'+host+'/ws');
 ws.onopen=()=>$('conn').textContent='connected';
 ws.onclose=()=>{$('conn').textContent='disconnected, retrying…';setTimeout(connect,1000);};}
connect();
function send(l,r){if(ws&&ws.readyState===1)ws.send(l+' '+r);}
function mix(){const s=spd.value/100;let l=jy+jx,r=jy-jx;const m=Math.max(1,Math.abs(l),Math.abs(r));
 return [Math.round(l/m*s*100),Math.round(r/m*s*100)];}
function move(e){const b=pad.getBoundingClientRect(),R=b.width/2;let x=(e.clientX-b.left-R)/R,y=(e.clientY-b.top-R)/R;
 const d=Math.hypot(x,y);if(d>1){x/=d;y/=d;}jx=x;jy=-y;knob.style.left=(75+x*75)+'px';knob.style.top=(75+y*75)+'px';}
pad.onpointerdown=e=>{active=true;pad.setPointerCapture(e.pointerId);move(e);};
pad.onpointermove=e=>{if(active)move(e);};
pad.onpointerup=pad.onpointercancel=()=>{active=false;jx=jy=0;knob.style.left=knob.style.top='75px';send(0,0);};
setInterval(()=>{if(active){const [l,r]=mix();send(l,r);}},50);
async function ctl(q){try{await fetch('/control?'+q);}catch(e){}}
async function poll(){try{const s=await(await fetch('/status',{cache:'no-store'})).json();
 $('st').textContent='fw      '+s.fw+(s.rolled_back?'  (last update ROLLED BACK)':'')+
 '\nuptime  '+(s.uptime_ms/1000|0)+' s   boots '+s.boots+'   last reset '+s.reset+
 '\nvideo   '+s.size+'  q'+s.quality+'  '+s.fps.toFixed(1)+' fps   '+s.kb.toFixed(1)+' KB/frame'+
 '\nframe   grab '+s.grab_ms.toFixed(0)+' ms   send '+s.send_ms.toFixed(0)+' ms'+
 '\nwifi    ch '+s.channel+'   power '+s.tx_dbm+' dBm   phone signal '+s.rssi+' dBm'+
 '\nmotors  L '+s.duty_l+'  R '+s.duty_r+'   min duty '+s.min_duty;
 um=s.update_mode;$('um').textContent=um?'Leave update mode':'Update mode';
 $('home').textContent=!s.home?'home Wi-Fi not set (open settings below)':!s.update_mode?'update mode off (home Wi-Fi: '+s.home+')':
  s.home_ip?'update mode ON: on '+s.home+' as tiltcar.local ('+s.home_ip+', router signal '+s.home_rssi+' dBm). Video paused.':'update mode: joining '+s.home+'…';
}catch(e){$('st').textContent='no status (rebooting?)';}setTimeout(poll,1000);}
async function wifi(ssid,pass,msg){try{await fetch('/wifi',{method:'POST',body:new URLSearchParams({ssid,pass})});}catch(e){}
 $('home').textContent=msg;}
function saveWifi(){wifi($('ssid').value,$('pass').value,'saved');$('pass').value='';}
function forgetWifi(){wifi('','','forgotten');}
let um=false;
async function updateMode(){try{const r=await fetch('/updatemode'+(um?'?off=1':''),{method:'POST'});$('home').textContent=await r.text();}catch(e){}}
poll();
</script></body></html>)HTML";

// ---------------- port 80 handlers ----------------
static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t ws_handler(httpd_req_t *req) {
  if (req->method == HTTP_GET) {   // handshake
    int one = 1, fd = httpd_req_to_sockfd(req);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    Serial.println("ws: driver connected");
    return ESP_OK;
  }
  char buf[32];
  httpd_ws_frame_t f = {};
  f.payload = (uint8_t *)buf;
  esp_err_t err = httpd_ws_recv_frame(req, &f, sizeof(buf) - 1);
  if (err != ESP_OK) return err;
  if (f.type == HTTPD_WS_TYPE_TEXT) {
    buf[f.len] = 0;
    int l, r;
    if (sscanf(buf, "%d %d", &l, &r) == 2) setTargets(l, r);
  }
  return ESP_OK;
}

static esp_err_t drive_handler(httpd_req_t *req) {
  char q[48] = {0}, v[8];
  int l = 0, r = 0;
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
    if (httpd_query_key_value(q, "l", v, sizeof(v)) == ESP_OK) l = atoi(v);
    if (httpd_query_key_value(q, "r", v, sizeof(v)) == ESP_OK) r = atoi(v);
  }
  setTargets(l, r);
  return httpd_resp_sendstr(req, "ok");
}

static esp_err_t control_handler(httpd_req_t *req) {
  char q[64] = {0}, v[16];
  sensor_t *cam = esp_camera_sensor_get();
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
    if (cam && httpd_query_key_value(q, "size", v, sizeof(v)) == ESP_OK)
      cam->set_framesize(cam, !strcmp(v, "vga") ? FRAMESIZE_VGA : !strcmp(v, "cif") ? FRAMESIZE_CIF
                              : !strcmp(v, "qqvga") ? FRAMESIZE_QQVGA : FRAMESIZE_QVGA);
    if (cam && httpd_query_key_value(q, "quality", v, sizeof(v)) == ESP_OK)
      cam->set_quality(cam, constrain(atoi(v), 4, 63));
    if (httpd_query_key_value(q, "min", v, sizeof(v)) == ESP_OK)
      min_duty = constrain(atoi(v), 0, 200);
    if (httpd_query_key_value(q, "tx", v, sizeof(v)) == ESP_OK) {
      int d = atoi(v);
      tx_power = d >= 19 ? WIFI_POWER_19_5dBm : d >= 17 ? WIFI_POWER_17dBm : d >= 15 ? WIFI_POWER_15dBm
               : d >= 13 ? WIFI_POWER_13dBm : d >= 11 ? WIFI_POWER_11dBm : WIFI_POWER_8_5dBm;
      WiFi.setTxPower(tx_power);
    }
  }
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_sendstr(req, "ok");
}

static void url_decode(char *s) {
  char *o = s;
  while (*s) {
    if (*s == '+') { *o++ = ' '; s++; }
    else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
      char h[3] = {s[1], s[2], 0};
      *o++ = (char)strtol(h, nullptr, 16);
      s += 3;
    } else *o++ = *s++;
  }
  *o = 0;
}

// POST /wifi   body "ssid=...&pass=..." (form-encoded). Empty ssid = forget.
static esp_err_t wifi_handler(httpd_req_t *req) {
  char body[512] = {0};
  int len = req->content_len;
  if (len <= 0 || len >= (int)sizeof(body)) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body"); return ESP_FAIL; }
  for (int got = 0; got < len;) {
    int n = httpd_req_recv(req, body + got, len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (n <= 0) return ESP_FAIL;
    got += n;
  }
  char ssid[200] = {0}, pass[200] = {0};
  httpd_query_key_value(body, "ssid", ssid, sizeof(ssid));
  httpd_query_key_value(body, "pass", pass, sizeof(pass));
  url_decode(ssid);
  url_decode(pass);
  if (strlen(ssid) > 32 || strlen(pass) > 63 || (strlen(pass) > 0 && strlen(pass) < 8)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid max 32 chars, password 8-63 chars (or empty for open)");
    return ESP_FAIL;
  }
  Preferences p;
  p.begin("wifi", false);
  p.putString("ssid", ssid);
  p.putString("pass", pass);
  p.end();
  home_ssid = ssid;
  home_pass = pass;
  Serial.printf("Home Wi-Fi %s\n", ssid[0] ? "saved" : "forgotten");
  return httpd_resp_sendstr(req, "saved");
}

// POST /updatemode        join home Wi-Fi (as well as TiltCar) until power-off
// POST /updatemode?off=1  leave update mode now
static esp_err_t updatemode_handler(httpd_req_t *req) {
  char q[16] = {0};
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && strstr(q, "off")) {
    sta_off_request = true;
    return httpd_resp_sendstr(req, "leaving update mode");
  }
  if (home_ssid.length() == 0) return httpd_resp_sendstr(req, "set your home Wi-Fi first (settings below)");
  sta_request = true;
  return httpd_resp_sendstr(req, "joining home Wi-Fi… (the phone may drop off TiltCar for a moment)");
}

static esp_err_t status_handler(httpd_req_t *req) {
  char json[700];
  sensor_t *cam = esp_camera_sensor_get();
  String hs = home_ssid;                     // keep the JSON valid whatever the network name is
  hs.replace("\\", "");
  hs.replace("\"", "'");
  String hip = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("");
  snprintf(json, sizeof(json),
           "{\"fw\":\"%s\",\"rolled_back\":%s,\"home\":\"%s\",\"home_ip\":\"%s\",\"update_mode\":%s,"
           "\"uptime_ms\":%lu,\"boots\":%lu,\"reset\":\"%s\","
           "\"camera\":%s,\"fps\":%.2f,\"clients\":%d,\"size\":\"%s\",\"quality\":%d,"
           "\"target_l\":%d,\"target_r\":%d,\"duty_l\":%d,\"duty_r\":%d,\"min_duty\":%d,"
           "\"cmd_age_ms\":%lu,\"heap\":%lu,\"tx_dbm\":%.1f,\"grab_ms\":%.1f,\"send_ms\":%.1f,"
           "\"kb\":%.1f,\"rssi\":%d,\"channel\":%d,\"home_rssi\":%d}",
           FW_VERSION, rolled_back ? "true" : "false", hs.c_str(), hip.c_str(), sta_enabled ? "true" : "false", (unsigned long)millis(), (unsigned long)boot_count,
           reason_str(reset_reason), camera_ok ? "true" : "false", stream_fps, (int)stream_clients,
           size_name(cam ? cam->status.framesize : FRAMESIZE_INVALID), cam ? cam->status.quality : -1,
           (int)target_l, (int)target_r, (int)duty_l, (int)duty_r, (int)min_duty,
           (unsigned long)(millis() - last_cmd_ms), (unsigned long)ESP.getFreeHeap(),
           (int)WiFi.getTxPower() / 4.0f, avg_grab_ms, avg_send_ms, avg_kb, phone_rssi, (int)WiFi.channel(),
           WiFi.status() == WL_CONNECTED ? (int)WiFi.RSSI() : 0);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  return httpd_resp_sendstr(req, json);
}

static esp_err_t capture_handler(httpd_req_t *req) {
  camera_fb_t *fb = camera_ok ? esp_camera_fb_get() : nullptr;
  if (!fb) { httpd_resp_send_500(req); return ESP_FAIL; }
  httpd_resp_set_type(req, "image/jpeg");
  esp_err_t res = httpd_resp_send(req, (const char *)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return res;
}

static esp_err_t ota_fail(httpd_req_t *req, const char *why) {
  Serial.printf("OTA failed: %s\n", why);
  if (Update.isRunning()) Update.abort();
  ota_active = false;
  httpd_resp_set_status(req, "500 Internal Server Error");
  httpd_resp_sendstr(req, why);
  return ESP_OK;
}

// POST /update   body = firmware .bin
static esp_err_t update_handler(httpd_req_t *req) {
  size_t total = req->content_len;
  if (total == 0) return ota_fail(req, "empty body");
  ota_active = true;                       // motors off, video paused
  Serial.printf("OTA: receiving %u bytes\n", (unsigned)total);
  if (!Update.begin(total)) return ota_fail(req, Update.errorString());
  static uint8_t buf[4096];                // static: httpd task stack is small
  size_t got = 0;
  int timeouts = 0;
  while (got < total) {
    int n = httpd_req_recv(req, (char *)buf, std::min(sizeof(buf), total - got));
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
    if (n <= 0) return ota_fail(req, "upload interrupted");
    if (Update.write(buf, n) != (size_t)n) return ota_fail(req, Update.errorString());
    got += n;
    timeouts = 0;
  }
  if (!Update.end(true)) return ota_fail(req, Update.errorString());
  Serial.println("OTA: done, rebooting");
  httpd_resp_sendstr(req, "OK: firmware written, rebooting\n");
  reboot_at = millis() + 500;
  return ESP_OK;
}

// ---------------- port 81: MJPEG stream ----------------
#define PART_BOUNDARY "123456789000000000000987654321"
static const char *STREAM_HTTP_HEADER =
    "HTTP/1.1 200 OK\r\n"
    "Content-Type: multipart/x-mixed-replace;boundary=" PART_BOUNDARY "\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "Cache-Control: no-store\r\n"
    "Connection: close\r\n\r\n";
static const char *STREAM_PART = "\r\n--" PART_BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

static bool send_all(httpd_req_t *req, const char *buf, size_t len) {
  while (len > 0) {
    int n = httpd_send(req, buf, len);
    if (n <= 0) return false;
    buf += n; len -= n;
  }
  return true;
}

static esp_err_t stream_handler(httpd_req_t *req) {
  if (!camera_ok || sta_enabled) { httpd_resp_send_500(req); return ESP_FAIL; }
  int one = 1, fd = httpd_req_to_sockfd(req);
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  if (!send_all(req, STREAM_HTTP_HEADER, strlen(STREAM_HTTP_HEADER))) return ESP_FAIL;
  stream_clients = stream_clients + 1;
  char part[128];
  while (!ota_active && !sta_enabled) {   // video pauses in update mode (radio is busy with two links)
    int64_t t0 = esp_timer_get_time();
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) break;
    int64_t t1 = esp_timer_get_time();
    size_t n = snprintf(part, sizeof(part), STREAM_PART, (unsigned)fb->len);
    bool ok = send_all(req, part, n) && send_all(req, (const char *)fb->buf, fb->len);
    size_t len = fb->len;
    esp_camera_fb_return(fb);
    if (!ok) break;
    int64_t t2 = esp_timer_get_time();
    acc_grab_us = acc_grab_us + (uint32_t)(t1 - t0);
    acc_send_us = acc_send_us + (uint32_t)(t2 - t1);
    acc_bytes = acc_bytes + len;
    acc_n = acc_n + 1;
    frames_total = frames_total + 1;
  }
  stream_clients = stream_clients - 1;
  return ESP_FAIL;   // raw response written; let httpd close the socket
}

// ---------------- setup ----------------
// Scan the air and pick the least crowded of channels 1, 6, 11 (takes ~2 s).
static int pick_channel() {
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks(false, true);
  long score[3] = {0, 0, 0};
  const int chans[3] = {1, 6, 11};
  for (int i = 0; i < n; i++) {
    int ch = WiFi.channel(i), w = constrain(WiFi.RSSI(i) + 100, 1, 70);   // stronger neighbour = worse
    for (int k = 0; k < 3; k++) {
      int d = abs(ch - chans[k]);
      if (d < 5) score[k] += (long)w * (5 - d);                          // channels overlap +-4
    }
  }
  WiFi.scanDelete();
  int best = 0;
  for (int k = 1; k < 3; k++) if (score[k] < score[best]) best = k;
  Serial.printf("Wi-Fi scan: %d networks, crowding ch1=%ld ch6=%ld ch11=%ld -> using ch%d\n", n, score[0], score[1],
                score[2], chans[best]);
  return chans[best];
}
static bool start_camera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM; c.pin_d1 = Y3_GPIO_NUM; c.pin_d2 = Y4_GPIO_NUM; c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM; c.pin_d5 = Y7_GPIO_NUM; c.pin_d6 = Y8_GPIO_NUM; c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM; c.pin_pclk = PCLK_GPIO_NUM; c.pin_vsync = VSYNC_GPIO_NUM; c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM; c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM; c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_QVGA;       // 320x240: low lag for driving; VGA via the page
  c.jpeg_quality = 12;
  c.fb_count = psramFound() ? 2 : 1;
  c.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) { Serial.printf("Camera init FAILED 0x%x (driving still works)\n", err); return false; }
  return true;
}

static bool start_servers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = 80;
  cfg.ctrl_port = 32768;
  cfg.max_uri_handlers = 10;
  cfg.task_priority = tskIDLE_PRIORITY + 6;   // control beats video
  cfg.lru_purge_enable = true;
  httpd_uri_t uris[] = {
      {.uri = "/",        .method = HTTP_GET,  .handler = index_handler,   .user_ctx = nullptr},
      {.uri = "/ws",      .method = HTTP_GET,  .handler = ws_handler,      .user_ctx = nullptr, .is_websocket = true},
      {.uri = "/drive",   .method = HTTP_GET,  .handler = drive_handler,   .user_ctx = nullptr},
      {.uri = "/status",  .method = HTTP_GET,  .handler = status_handler,  .user_ctx = nullptr},
      {.uri = "/control", .method = HTTP_GET,  .handler = control_handler, .user_ctx = nullptr},
      {.uri = "/capture", .method = HTTP_GET,  .handler = capture_handler, .user_ctx = nullptr},
      {.uri = "/update",  .method = HTTP_POST, .handler = update_handler,  .user_ctx = nullptr},
      {.uri = "/wifi",    .method = HTTP_POST, .handler = wifi_handler,    .user_ctx = nullptr},
      {.uri = "/updatemode", .method = HTTP_POST, .handler = updatemode_handler, .user_ctx = nullptr},
  };
  if (httpd_start(&web_httpd, &cfg) != ESP_OK) { Serial.println("port 80 server failed"); return false; }
  for (auto &u : uris) httpd_register_uri_handler(web_httpd, &u);

  cfg.server_port = 81;
  cfg.ctrl_port = 32769;
  cfg.task_priority = tskIDLE_PRIORITY + 5;
  httpd_uri_t str = {.uri = "/stream", .method = HTTP_GET, .handler = stream_handler, .user_ctx = nullptr};
  if (httpd_start(&stream_httpd, &cfg) == ESP_OK) httpd_register_uri_handler(stream_httpd, &str);
  else Serial.println("port 81 server failed");
  return true;
}

void setup() {
  // motors off before anything else
  for (int p : {PIN_L1, PIN_L2, PIN_R1, PIN_R2}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  pinMode(PIN_LED, OUTPUT); digitalWrite(PIN_LED, LOW);

  reset_reason = esp_reset_reason();
  if (reset_reason == ESP_RST_POWERON) boot_count = 0;
  boot_count++;

  Serial.begin(115200);
  Serial.printf("\n== TiltCar fw %s ==  boot #%lu, last reset: %s\n", FW_VERSION, (unsigned long)boot_count,
                reason_str(reset_reason));

  esp_ota_img_states_t st;
  pending_verify = esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
                   st == ESP_OTA_IMG_PENDING_VERIFY;
  rolled_back = esp_ota_get_last_invalid_partition() != nullptr;
  if (pending_verify) Serial.println("New firmware: on trial until it has run 10 s");
  if (rolled_back) Serial.println("Note: a previous update failed and was rolled back");

  pwmPin(PIN_L1, 4); pwmPin(PIN_L2, 5); pwmPin(PIN_R1, 6); pwmPin(PIN_R2, 7);
  xTaskCreatePinnedToCore(motor_task, "motors", 3072, nullptr, configMAX_PRIORITIES - 2, nullptr, 1);

  camera_ok = start_camera();

  Preferences p;
  if (p.begin("wifi", true)) {
    home_ssid = p.getString("ssid", "");
    home_pass = p.getString("pass", "");
    p.end();
  }

  if (reset_reason == ESP_RST_POWERON || reset_reason == ESP_RST_BROWNOUT) update_mode_magic = 0;
  if (update_mode_magic == UPDATE_MODE_MAGIC && home_ssid.length()) sta_request = true;   // resume after OTA restart

  WiFi.persistent(false);
  WiFi.setHostname(MDNS_NAME);
  ap_channel = pick_channel();
  WiFi.mode(WIFI_AP);                      // TiltCar only; update mode adds home Wi-Fi on request
  WiFi.softAP(AP_SSID, AP_PASS, ap_channel);
  esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20);   // 20 MHz: sturdier in busy air
  WiFi.setSleep(false);
  WiFi.setTxPower(tx_power);
  if (MDNS.begin(MDNS_NAME)) MDNS.addService("http", "tcp", 80);
  servers_ok = start_servers();
  Serial.printf("Join \"%s\" / %s, open http://%s\n", AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
  blink(servers_ok ? 2 : 6);   // 2 blinks = ready
}

void loop() {
  uint32_t now = millis();

  // OTA trial: keep the new firmware only if it came up properly
  if (pending_verify && !fw_confirmed) {
    if (servers_ok && now > 10000) {
      esp_ota_mark_app_valid_cancel_rollback();
      fw_confirmed = true;
      Serial.println("New firmware confirmed");
    } else if (now > 30000) {
      Serial.println("New firmware unhealthy -> rolling back");
      esp_ota_mark_app_invalid_rollback_and_reboot();
    }
  }

  if (reboot_at && (int32_t)(now - reboot_at) >= 0) ESP.restart();

  // Update mode: join home Wi-Fi alongside TiltCar
  if (sta_request) {
    sta_request = false;
    if (!sta_enabled) {
      Serial.printf("Update mode: joining home Wi-Fi \"%s\"\n", home_ssid.c_str());
      WiFi.mode(WIFI_AP_STA);
      WiFi.setSleep(false);                  // no modem sleep: it made the home link drop/stall
      WiFi.setAutoReconnect(true);
      WiFi.begin(home_ssid.c_str(), home_pass.c_str());
      WiFi.setTxPower(WIFI_POWER_19_5dBm);  // full power to reach the router; restored on exit
      sta_enabled = true;
      update_mode_magic = UPDATE_MODE_MAGIC;
      sta_announced = false;
      sta_down_since = now;
    }
  }
  if (sta_enabled) {
    if (WiFi.status() == WL_CONNECTED) {
      sta_down_since = 0;
      if (!sta_announced) {
        sta_announced = true;
        WiFi.setSleep(false);
        WiFi.setTxPower(WIFI_POWER_19_5dBm);
        Serial.printf("Update mode ON: http://%s.local  (%s)\n", MDNS_NAME, WiFi.localIP().toString().c_str());
      }
    } else {
      if (!sta_down_since) sta_down_since = now;
      if (now - sta_down_since > STA_GIVE_UP_MS) sta_off_request = true;   // not found / lost
    }
    if (sta_off_request) {
      Serial.println("Update mode off: TiltCar only");
      WiFi.setAutoReconnect(false);
      WiFi.disconnect();
      WiFi.mode(WIFI_AP);
      WiFi.setSleep(false);
      WiFi.setTxPower(tx_power);
      sta_enabled = false;
      update_mode_magic = 0;
    }
  }
  sta_off_request = false;

  static uint32_t last = 0, lastFrames = 0;
  if (now - last >= 2000) {
    stream_fps = (frames_total - lastFrames) * 1000.0f / (now - last);
    lastFrames = frames_total;
    last = now;
    uint32_t n = acc_n;
    if (n) {
      avg_grab_ms = acc_grab_us / 1000.0f / n;
      avg_send_ms = acc_send_us / 1000.0f / n;
      avg_kb = acc_bytes / 1024.0f / n;
    }
    acc_grab_us = 0; acc_send_us = 0; acc_bytes = 0; acc_n = 0;
    wifi_sta_list_t sl;
    phone_rssi = (esp_wifi_ap_get_sta_list(&sl) == ESP_OK && sl.num > 0) ? sl.sta[0].rssi : 0;
    Serial.printf("%.1f fps | grab %.1f ms send %.1f ms %.1f KB | ch %d tx %.1f dBm phone %d dBm router %d dBm | L %d R %d | %d client(s)\n",
                  stream_fps, avg_grab_ms, avg_send_ms, avg_kb, (int)WiFi.channel(), (int)WiFi.getTxPower() / 4.0f,
                  phone_rssi, WiFi.status() == WL_CONNECTED ? (int)WiFi.RSSI() : 0, (int)duty_l, (int)duty_r,
                  WiFi.softAPgetStationNum());
  }
  delay(20);
}
