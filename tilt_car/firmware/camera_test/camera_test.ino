// =====================================================================
//  Tilt Car — camera test  (Phase 3 of BUILD_GUIDE.md)
//
//  Board : "AI Thinker ESP32-CAM"   (Arduino-ESP32 core 3.x or 4.x)
//          (PSRAM is enabled by default on this board profile)
//
//  The car makes its own Wi-Fi network — no router or password editing:
//     1. Flash it, then power the ESP32-CAM-MB from the POWER BANK
//        (a USB hub can't supply the current spikes -> brownout resets)
//     2. iPhone: Settings -> Wi-Fi -> join "TiltCar" (password tiltcar123)
//        (iOS will say "No Internet Connection" — expected, stay joined)
//     3. Safari: http://192.168.4.1
//
//  Two web servers, like Espressif's CameraWebServer example:
//     port 80 : page, /status (JSON), /capture (one JPEG)
//     port 81 : /stream (MJPEG) — it blocks forever, so it gets its own server
//
//  The page shows uptime, boot count and last reset reason. If "boots" keeps
//  climbing or the reason says BROWNOUT, the board is losing power.
// =====================================================================
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include <WiFi.h>
#include "lwip/sockets.h"

const char *AP_SSID = "TiltCar";
const char *AP_PASS = "tiltcar123";               // min 8 chars
const wifi_power_t TX_POWER = WIFI_POWER_13dBm;   // lower = smaller current spikes; plenty for a room

// AI Thinker ESP32-CAM pin map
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
#define FLASH_LED_PIN 4

#define PART_BOUNDARY "123456789000000000000987654321"
// The stream is written straight to the socket (no HTTP chunked encoding) and
// with TCP_NODELAY, so each frame goes out as one header write + one JPEG write.
static const char *STREAM_HTTP_HEADER =
    "HTTP/1.1 200 OK\r\n"
    "Content-Type: multipart/x-mixed-replace;boundary=" PART_BOUNDARY "\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "Cache-Control: no-store\r\n"
    "Connection: close\r\n\r\n";
static const char *STREAM_PART = "\r\n--" PART_BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

static httpd_handle_t web_httpd = nullptr;
static httpd_handle_t stream_httpd = nullptr;

// survives software/brownout resets (not power-on): counts reboots
RTC_NOINIT_ATTR static uint32_t boot_count;
static esp_reset_reason_t reset_reason;

static volatile uint32_t frames_total = 0;
static volatile int stream_clients = 0;
static float stream_fps = 0;
// per-frame timing, accumulated by the stream task, averaged every 2 s in loop()
static volatile uint32_t acc_grab_us = 0, acc_send_us = 0, acc_bytes = 0, acc_n = 0;
static float avg_grab_ms = 0, avg_send_ms = 0, avg_kb = 0;

static const char *reason_str(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:  return "POWER_ON";
    case ESP_RST_BROWNOUT: return "BROWNOUT (power dipped!)";
    case ESP_RST_SW:       return "SOFTWARE";
    case ESP_RST_PANIC:    return "CRASH";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "WATCHDOG";
    case ESP_RST_EXT:      return "RESET_BUTTON";
    default:               return "OTHER";
  }
}

static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>TiltCar camera test</title>
<style>
body{margin:0;background:#111;color:#ddd;font:15px -apple-system,sans-serif;text-align:center}
img{width:100%;max-width:800px;display:block;margin:0 auto;background:#222;min-height:200px}
#st{font:13px ui-monospace,monospace;white-space:pre;text-align:left;display:inline-block;margin:10px}
button{font-size:16px;margin:6px;padding:10px 16px;border-radius:10px;border:0;background:#2b6cff;color:#fff}
</style></head><body>
<img id="v">
<div><button onclick="mode('stream')">Stream (MJPEG)</button><button onclick="mode('snap')">Snapshot loop</button></div>
<div><button onclick="ctl('size=qvga')">QVGA</button><button onclick="ctl('size=cif')">CIF</button><button onclick="ctl('size=vga')">VGA</button><button onclick="ctl('size=svga')">SVGA</button></div>
<div><button onclick="ctl('quality=10')">Q10 sharp</button><button onclick="ctl('quality=15')">Q15</button><button onclick="ctl('quality=25')">Q25 small</button></div>
<div id="st">loading…</div>
<script>
const host = location.hostname;
const v = document.getElementById('v'), st = document.getElementById('st');
let snapping = false, snapN = 0, snapT0 = 0, snapFps = 0, m = 'stream';
function mode(x){
  m = x; snapping = false;
  if (x === 'stream') { v.src = 'http://' + host + ':81/stream?t=' + Date.now(); }
  else { v.removeAttribute('src'); snapping = true; snapN = 0; snapT0 = performance.now(); snap(); }
}
async function ctl(q){ try { await fetch('/control?' + q, {cache:'no-store'}); } catch(e) {} }
async function snap(){
  if (!snapping) return;
  try {
    const r = await fetch('/capture?t=' + Date.now(), {cache:'no-store'});
    const b = await r.blob(); const u = URL.createObjectURL(b);
    v.onload = () => URL.revokeObjectURL(u); v.src = u;
    snapN++; snapFps = snapN / ((performance.now() - snapT0) / 1000);
  } catch(e) { await new Promise(r => setTimeout(r, 300)); }
  snap();
}
async function poll(){
  try {
    const s = await (await fetch('/status', {cache:'no-store'})).json();
    st.textContent =
      'mode          : ' + m + (m === 'snap' ? '  (' + snapFps.toFixed(1) + ' fps)' : '') + '\n' +
      'uptime        : ' + (s.uptime_ms/1000).toFixed(0) + ' s\n' +
      'boots         : ' + s.boots + '\n' +
      'last reset    : ' + s.reset + '\n' +
      'stream fps    : ' + s.fps.toFixed(1) + '  (server side)\n' +
      'frame         : ' + s.size + '  q' + s.quality + '  ' + s.kb.toFixed(1) + ' KB\n' +
      'per frame     : grab ' + s.grab_ms.toFixed(1) + ' ms   send ' + s.send_ms.toFixed(1) + ' ms\n' +
      'wifi tx       : ' + s.tx_dbm.toFixed(1) + ' dBm\n' +
      'stream clients: ' + s.clients + '\n' +
      'frames sent   : ' + s.frames + '\n' +
      'free heap     : ' + s.heap + '  psram: ' + s.psram;
  } catch(e) { st.textContent = 'status: no answer (board rebooting or Wi-Fi dropped?)'; }
  setTimeout(poll, 1000);
}
mode('stream'); poll();
</script></body></html>)HTML";

// ---------------- port 80 handlers ----------------
static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static const char *size_name(framesize_t f) {
  switch (f) {
    case FRAMESIZE_QQVGA: return "QQVGA 160x120";
    case FRAMESIZE_QVGA:  return "QVGA 320x240";
    case FRAMESIZE_CIF:   return "CIF 400x296";
    case FRAMESIZE_VGA:   return "VGA 640x480";
    case FRAMESIZE_SVGA:  return "SVGA 800x600";
    default:              return "?";
  }
}

// /control?size=qvga|cif|vga|svga  and/or  &quality=10..40
static esp_err_t control_handler(httpd_req_t *req) {
  char q[64] = {0}, v[16];
  sensor_t *cam = esp_camera_sensor_get();
  if (cam && httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
    if (httpd_query_key_value(q, "size", v, sizeof(v)) == ESP_OK) {
      framesize_t f = !strcmp(v, "qvga") ? FRAMESIZE_QVGA : !strcmp(v, "cif") ? FRAMESIZE_CIF
                    : !strcmp(v, "svga") ? FRAMESIZE_SVGA : FRAMESIZE_VGA;
      cam->set_framesize(cam, f);
    }
    if (httpd_query_key_value(q, "quality", v, sizeof(v)) == ESP_OK)
      cam->set_quality(cam, constrain(atoi(v), 4, 63));
  }
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, "ok", 2);
}

static esp_err_t status_handler(httpd_req_t *req) {
  char json[420];
  sensor_t *cam = esp_camera_sensor_get();
  snprintf(json, sizeof(json),
           "{\"uptime_ms\":%lu,\"boots\":%lu,\"reset\":\"%s\",\"fps\":%.2f,\"clients\":%d,"
           "\"frames\":%lu,\"heap\":%lu,\"psram\":%lu,\"size\":\"%s\",\"quality\":%d,"
           "\"kb\":%.1f,\"grab_ms\":%.1f,\"send_ms\":%.1f,\"tx_dbm\":%.1f}",
           (unsigned long)millis(), (unsigned long)boot_count, reason_str(reset_reason), stream_fps,
           (int)stream_clients, (unsigned long)frames_total, (unsigned long)ESP.getFreeHeap(),
           (unsigned long)ESP.getFreePsram(), size_name(cam ? cam->status.framesize : FRAMESIZE_INVALID),
           cam ? cam->status.quality : -1, avg_kb, avg_grab_ms, avg_send_ms, (int)WiFi.getTxPower() / 4.0f);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t capture_handler(httpd_req_t *req) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) { httpd_resp_send_500(req); return ESP_FAIL; }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t res = httpd_resp_send(req, (const char *)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return res;
}

// ---------------- port 81: MJPEG stream ----------------
// send everything, looping over partial writes
static bool send_all(httpd_req_t *req, const char *buf, size_t len) {
  while (len > 0) {
    int n = httpd_send(req, buf, len);
    if (n <= 0) return false;
    buf += n; len -= n;
  }
  return true;
}

static esp_err_t stream_handler(httpd_req_t *req) {
  int fd = httpd_req_to_sockfd(req);
  int one = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));   // no Nagle stalls

  if (!send_all(req, STREAM_HTTP_HEADER, strlen(STREAM_HTTP_HEADER))) return ESP_FAIL;
  stream_clients = stream_clients + 1;
  Serial.println("stream: client connected");

  char part[128];
  while (true) {
    int64_t t0 = esp_timer_get_time();
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { Serial.println("stream: frame grab failed"); break; }
    int64_t t1 = esp_timer_get_time();
    size_t n = snprintf(part, sizeof(part), STREAM_PART, (unsigned)fb->len);
    bool ok = send_all(req, part, n) && send_all(req, (const char *)fb->buf, fb->len);
    size_t len = fb->len;
    esp_camera_fb_return(fb);
    if (!ok) break;   // client went away
    int64_t t2 = esp_timer_get_time();
    acc_grab_us = acc_grab_us + (uint32_t)(t1 - t0);
    acc_send_us = acc_send_us + (uint32_t)(t2 - t1);
    acc_bytes = acc_bytes + len;
    acc_n = acc_n + 1;
    frames_total = frames_total + 1;
  }
  stream_clients = stream_clients - 1;
  Serial.println("stream: client left");
  return ESP_FAIL;   // we wrote a raw HTTP response; tell httpd to close the socket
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
  c.frame_size = FRAMESIZE_VGA;        // 640x480; FRAMESIZE_QVGA (320x240) = smoother
  c.jpeg_quality = 12;                 // 10 = better, 20 = smaller/faster
  c.fb_count = psramFound() ? 2 : 1;
  c.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;    // always the newest frame (low lag)
  if (!psramFound()) c.frame_size = FRAMESIZE_QVGA;

  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) { Serial.printf("Camera init FAILED 0x%x — check the ribbon cable\n", err); return false; }
  return true;
}

static void start_servers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = 80;
  cfg.ctrl_port = 32768;
  cfg.max_uri_handlers = 8;
  httpd_uri_t idx = {.uri = "/",        .method = HTTP_GET, .handler = index_handler,   .user_ctx = nullptr};
  httpd_uri_t sta = {.uri = "/status",  .method = HTTP_GET, .handler = status_handler,  .user_ctx = nullptr};
  httpd_uri_t cap = {.uri = "/capture", .method = HTTP_GET, .handler = capture_handler, .user_ctx = nullptr};
  httpd_uri_t ctl = {.uri = "/control", .method = HTTP_GET, .handler = control_handler, .user_ctx = nullptr};
  if (httpd_start(&web_httpd, &cfg) == ESP_OK) {
    httpd_register_uri_handler(web_httpd, &ctl);
    httpd_register_uri_handler(web_httpd, &idx);
    httpd_register_uri_handler(web_httpd, &sta);
    httpd_register_uri_handler(web_httpd, &cap);
  } else Serial.println("port 80 server failed");

  cfg.server_port = 81;
  cfg.ctrl_port = 32769;
  httpd_uri_t str = {.uri = "/stream", .method = HTTP_GET, .handler = stream_handler, .user_ctx = nullptr};
  if (httpd_start(&stream_httpd, &cfg) == ESP_OK) httpd_register_uri_handler(stream_httpd, &str);
  else Serial.println("port 81 server failed");
}

void setup() {
  // keep the motor pins low even in this test (in case the board is already wired)
  for (int p : {12, 13, 14, 15}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  pinMode(FLASH_LED_PIN, OUTPUT); digitalWrite(FLASH_LED_PIN, LOW);

  reset_reason = esp_reset_reason();
  if (reset_reason == ESP_RST_POWERON) boot_count = 0;
  boot_count++;

  Serial.begin(115200);
  Serial.printf("\n== TiltCar camera test ==  boot #%lu, last reset: %s\n", (unsigned long)boot_count, reason_str(reset_reason));
  Serial.printf("PSRAM: %s\n", psramFound() ? "yes" : "NO");

  if (!start_camera()) return;

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  WiFi.setSleep(false);
  WiFi.setTxPower(TX_POWER);
  Serial.printf("Join Wi-Fi \"%s\" / %s, then open http://%s\n", AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
  start_servers();
}

void loop() {
  static uint32_t last = 0, lastFrames = 0;
  uint32_t now = millis();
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
    Serial.printf("%.1f fps | grab %.1f ms  send %.1f ms  %.1f KB/frame | %d stream, %d Wi-Fi client(s)\n",
                  stream_fps, avg_grab_ms, avg_send_ms, avg_kb, (int)stream_clients, WiFi.softAPgetStationNum());
  }
  delay(10);
}
