#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <Update.h>
#include <driver/spi_slave.h>
#include <driver/gpio.h>
#include "mainsail_html_gz.h"
#include "slicer_js_gz.h"

#define WIFI_BUFFER_SIZE 1024
#define WIFI_MSG_LENGTH  1020

static WebServer server(80);
static Preferences prefs;
static SemaphoreHandle_t spi_mutex;

DMA_ATTR static uint8_t spi_tx_buf[WIFI_BUFFER_SIZE];
DMA_ATTR static uint8_t spi_rx_buf[WIFI_BUFFER_SIZE];

static String   live_status = "0.0|0.0|0.0|0.00|25.00|0.00|25.00|0.00|25.00|0|100|0|0|0|0|0|0|0|0|0||0|0|0|395.00|395.00|D3";
static const int GCODE_Q_CAP = 8;
static String   gcode_q[GCODE_Q_CAP];
static uint8_t  gq_head = 0, gq_tail = 0, gq_cnt = 0;
static String   pending_gcode = "";
static bool     has_pending_gcode = false;
static uint8_t  gcode_retries = 0;
static uint8_t  gcode_wait_frames = 0;
static uint32_t gcode_cmd_seq = 0;

static void gcode_q_push(const String &cmd) {
  if (gq_cnt >= GCODE_Q_CAP) {
    gq_head = (uint8_t)((gq_head + 1) % GCODE_Q_CAP);
    gq_cnt--;
  }
  gcode_q[gq_tail] = cmd;
  gq_tail = (uint8_t)((gq_tail + 1) % GCODE_Q_CAP);
  gq_cnt++;
}

static bool gcode_q_pop(String &out) {
  if (gq_cnt == 0) return false;
  out = gcode_q[gq_head];
  gq_head = (uint8_t)((gq_head + 1) % GCODE_Q_CAP);
  gq_cnt--;
  return true;
}

static String   file_list_raw = "";
static uint8_t  req_file_list_retries = 0;
static String   del_file_name = "";

struct FileRec { String name; uint32_t size; };
static const int MAX_FILES = 24;
static FileRec  file_recs[MAX_FILES];
static int      file_rec_count = 0;

static String to_83_gcode_name(String raw) {
  int slash = raw.lastIndexOf('/');
  if (slash >= 0) raw = raw.substring(slash + 1);
  int bslash = raw.lastIndexOf('\\');
  if (bslash >= 0) raw = raw.substring(bslash + 1);
  raw.trim();
  if (raw.equalsIgnoreCase("firmware.bin")) return "firmware.bin";
  if (raw.equalsIgnoreCase("ota.bin")) return "ota.bin";
  String low = raw; low.toLowerCase();
  if (low.endsWith(".gcode")) raw = raw.substring(0, raw.length() - 6);
  else if (low.endsWith(".gco")) raw = raw.substring(0, raw.length() - 4);
  else if (low.endsWith(".g")) raw = raw.substring(0, raw.length() - 2);
  String stem = "";
  for (size_t i = 0; i < raw.length() && stem.length() < 8; i++) {
    char c = raw[i];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) stem += c;
  }
  if (stem.length() == 0) stem = "JOB";
  return stem + ".GCO";
}

static void save_file_recs() {
  String s = "";
  for (int i = 0; i < file_rec_count; i++) {
    s += file_recs[i].name + ":" + String(file_recs[i].size) + "\n";
  }
  prefs.begin("files", false);
  prefs.putString("list", s);
  prefs.end();
}

static void load_file_recs() {
  file_rec_count = 0;
  prefs.begin("files", true);
  String s = prefs.getString("list", "");
  prefs.end();
  int pos = 0;
  while (pos < (int)s.length() && file_rec_count < MAX_FILES) {
    int nl = s.indexOf('\n', pos);
    if (nl < 0) nl = s.length();
    String line = s.substring(pos, nl); line.trim();
    pos = nl + 1;
    int col = line.indexOf(':');
    if (col > 0) {
      file_recs[file_rec_count].name = line.substring(0, col);
      file_recs[file_rec_count].size = (uint32_t)line.substring(col + 1).toInt();
      file_rec_count++;
    }
  }
}

static void record_uploaded_file(const String &name, uint32_t sz) {
  if (name.equalsIgnoreCase("firmware.bin") || name.equalsIgnoreCase("ota.bin")) return;
  if (name.length() == 0 || sz == 0) return;
  int found = -1;
  for (int i = 0; i < file_rec_count; i++) {
    if (file_recs[i].name.equalsIgnoreCase(name)) { found = i; break; }
  }
  if (found >= 0) {
    for (int i = found; i > 0; i--) file_recs[i] = file_recs[i - 1];
  } else {
    int lim = (file_rec_count < MAX_FILES) ? file_rec_count : (MAX_FILES - 1);
    for (int i = lim; i > 0; i--) file_recs[i] = file_recs[i - 1];
    if (file_rec_count < MAX_FILES) file_rec_count++;
  }
  file_recs[0].name = name;
  file_recs[0].size = sz;
  save_file_recs();
}

static void remove_recorded_file(const String &name) {
  int found = -1;
  for (int i = 0; i < file_rec_count; i++) {
    if (file_recs[i].name.equalsIgnoreCase(name)) { found = i; break; }
  }
  if (found >= 0) {
    for (int i = found; i < file_rec_count - 1; i++) file_recs[i] = file_recs[i + 1];
    file_rec_count--;
    save_file_recs();
  }
}

static volatile bool spi_upload_start = false;
static uint8_t       spi_upload_start_wait = 0;
static volatile bool spi_upload_acked = false;
static volatile bool spi_upload_failed = false;
static String        spi_upload_fail_reason = "";
static String        spi_upload_name = "";
static uint32_t      spi_upload_total = 0;
static uint32_t      spi_upload_sent = 0;
static volatile bool spi_chunk_ready = false;
static uint32_t      spi_chunk_id = 0;
static uint16_t      spi_chunk_len = 0;
static uint8_t       spi_chunk_buf[1016];
static volatile bool spi_upload_end_pending = false;
static volatile bool spi_uploading_now = false;
static volatile uint32_t spi_acked_block = 0;
static volatile bool     spi_upload_v13 = false;
static volatile bool     spi_upload_file_ok = false;
static uint32_t          spi_last_sent_chunk = 0;
static uint32_t          dbg_chunk_retries = 0;

static uint32_t dbg_rx_total = 0;
static uint32_t dbg_rx_valid = 0;
static uint32_t dbg_rx_bad = 0;
static uint32_t dbg_rx_0d = 0;
static uint32_t dbg_tx_07 = 0;
static uint32_t dbg_tx_03 = 0;
static uint32_t dbg_rx_03 = 0;
static uint32_t dbg_tx_09 = 0;
static uint32_t dbg_tx_0a = 0;
static uint32_t dbg_tx_0b = 0;
static uint32_t dbg_rx_0c = 0;
static uint32_t dbg_last_resend = 0;
static uint32_t dbg_spi_tmo = 0;
static uint8_t  armed_tx_code = 0;
static bool     armed_gcode_sent = false;
static bool     armed_del_sent = false;
static bool     armed_files_sent = false;
static bool     armed_start_sent = false;
static bool     armed_chunk_sent = false;
static bool     armed_end_sent = false;
static uint8_t  dbg_last_code = 0;
static uint8_t  dbg_bus_idx = 0;

static const int CONSOLE_CAP = 48;
static String   console_ring[CONSOLE_CAP];
static uint32_t console_seq = 0;

static void push_console(const String &s) {
  console_ring[console_seq % CONSOLE_CAP] = s;
  console_seq++;
}

static void finalize_tx_frame(uint8_t code) {
  spi_tx_buf[0] = 0xFF;
  spi_tx_buf[1] = 0xFF;
  spi_tx_buf[2] = code;
  uint32_t sum = 0;
  for (size_t i = 0; i < WIFI_BUFFER_SIZE - 1; i++) sum += spi_tx_buf[i];
  spi_tx_buf[WIFI_BUFFER_SIZE - 1] = (uint8_t)(sum & 0xFF);
}

static bool is_readonly_query(const String &cmd) {
  return cmd.startsWith("M115") || cmd.startsWith("M119") ||
         cmd.startsWith("TL_CFG") || cmd.startsWith("M503");
}

static void prepare_next_tx() {
  memset(spi_tx_buf, 0, WIFI_BUFFER_SIZE);
  armed_tx_code = 0;
  armed_gcode_sent = false;
  armed_del_sent = false;
  armed_files_sent = false;
  armed_start_sent = false;
  armed_chunk_sent = false;
  armed_end_sent = false;
  if (spi_upload_start && spi_upload_start_wait == 0) {
    uint8_t nlen = (uint8_t)min((size_t)spi_upload_name.length(), (size_t)32);
    uint8_t *ret = &spi_tx_buf[3];
    ret[0] = nlen;
    memcpy(&ret[1], spi_upload_name.c_str(), nlen);
    ret[1 + nlen] = 0xAA;
    ret[2 + nlen] = 0x55;
    ret[3 + nlen] = (spi_upload_total >> 24) & 0xFF;
    ret[4 + nlen] = (spi_upload_total >> 16) & 0xFF;
    ret[5 + nlen] = (spi_upload_total >> 8) & 0xFF;
    ret[6 + nlen] = spi_upload_total & 0xFF;
    armed_start_sent = true;
    armed_tx_code = 0x09;
    finalize_tx_frame(0x09);
  } else if (spi_upload_start && spi_upload_start_wait > 0) {
    spi_upload_start_wait--;
    if (WiFi.status() == WL_CONNECTED) {
      String ip = WiFi.localIP().toString();
      memcpy(&spi_tx_buf[3], ip.c_str(), min((size_t)ip.length(), (size_t)30));
      armed_tx_code = 0x06;
      finalize_tx_frame(0x06);
    } else {
      armed_tx_code = 0x08;
      finalize_tx_frame(0x08);
    }
  } else if (spi_chunk_ready) {
    uint8_t *ret = &spi_tx_buf[3];
    ret[0] = (spi_chunk_id >> 16) & 0xFF;
    ret[1] = (spi_chunk_id >> 8) & 0xFF;
    ret[2] = spi_chunk_id & 0xFF;
    ret[3] = 0;
    memcpy(&ret[4], spi_chunk_buf, spi_chunk_len);
    armed_chunk_sent = true;
    armed_tx_code = 0x0A;
    finalize_tx_frame(0x0A);
  } else if (spi_upload_end_pending || (!spi_uploading_now && !spi_upload_start && !spi_chunk_ready && dbg_last_code == 0x0C)) {
    armed_end_sent = true;
    armed_tx_code = 0x0B;
    finalize_tx_frame(0x0B);
  } else if (!spi_uploading_now && (has_pending_gcode || gq_cnt > 0)) {
    if (!has_pending_gcode && gcode_q_pop(pending_gcode)) {
      has_pending_gcode = true;
      gcode_cmd_seq++;
      gcode_retries = 12;
      gcode_wait_frames = 0;
    }
    if (has_pending_gcode && gcode_retries > 0 && gcode_wait_frames == 0) {
      String framed = is_readonly_query(pending_gcode)
        ? pending_gcode
        : ("#" + String(gcode_cmd_seq) + ":" + pending_gcode);
      size_t n = min((size_t)framed.length(), (size_t)(WIFI_MSG_LENGTH - 1));
      memcpy(&spi_tx_buf[3], framed.c_str(), n);
      armed_gcode_sent = true;
      armed_tx_code = 0x07;
      finalize_tx_frame(0x07);
    } else if (gcode_wait_frames > 0) {
      gcode_wait_frames--;
      if (WiFi.status() == WL_CONNECTED) {
        String ip = WiFi.localIP().toString();
        memcpy(&spi_tx_buf[3], ip.c_str(), min((size_t)ip.length(), (size_t)30));
        armed_tx_code = 0x06;
        finalize_tx_frame(0x06);
      } else {
        armed_tx_code = 0x08;
        finalize_tx_frame(0x08);
      }
    } else {
      armed_tx_code = 0x08;
      finalize_tx_frame(0x08);
    }
  } else if (del_file_name.length() > 0 && !spi_uploading_now) {
    String dp = del_file_name.startsWith("/") ? del_file_name : ("/" + del_file_name);
    String cmd = "M30 " + dp;
    memcpy(&spi_tx_buf[3], cmd.c_str(), min((size_t)cmd.length(), (size_t)120));
    armed_del_sent = true;
    armed_tx_code = 0x07;
    finalize_tx_frame(0x07);
  } else if (req_file_list_retries > 0 && !spi_uploading_now) {
    armed_files_sent = true;
    armed_tx_code = 0x03;
    finalize_tx_frame(0x03);
  } else if (WiFi.status() == WL_CONNECTED) {
    if (gcode_wait_frames > 0) gcode_wait_frames--;
    String ip = WiFi.localIP().toString();
    memcpy(&spi_tx_buf[3], ip.c_str(), min((size_t)ip.length(), (size_t)30));
    armed_tx_code = 0x06;
    finalize_tx_frame(0x06);
  } else {
    armed_tx_code = 0x08;
    finalize_tx_frame(0x08);
  }
}

static void init_spi_bus(uint8_t idx) {
  spi_host_device_t host = (idx == 0) ? SPI3_HOST : SPI2_HOST;
  int mosi = (idx == 0) ? 23 : 13;
  int miso = (idx == 0) ? 19 : 12;
  int sclk = (idx == 0) ? 18 : 14;
  int cs   = (idx == 0) ? 5  : 15;

  spi_bus_config_t buscfg = {};
  buscfg.mosi_io_num = mosi;
  buscfg.miso_io_num = miso;
  buscfg.sclk_io_num = sclk;
  buscfg.quadwp_io_num = -1;
  buscfg.quadhd_io_num = -1;
  buscfg.max_transfer_sz = WIFI_BUFFER_SIZE;

  spi_slave_interface_config_t slvcfg = {};
  slvcfg.mode = 0;
  slvcfg.spics_io_num = cs;
  slvcfg.queue_size = 1;

  gpio_set_direction((gpio_num_t)cs, GPIO_MODE_INPUT);
  gpio_set_pull_mode((gpio_num_t)mosi, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode((gpio_num_t)sclk, GPIO_PULLDOWN_ONLY);
  gpio_set_pull_mode((gpio_num_t)cs, GPIO_PULLUP_ONLY);
  uint32_t t0 = millis();
  while (gpio_get_level((gpio_num_t)cs) == 0 && millis() - t0 < 50) delay(1);
  spi_slave_initialize(host, &buscfg, &slvcfg, SPI_DMA_CH_AUTO);
  gpio_set_drive_capability((gpio_num_t)miso, GPIO_DRIVE_CAP_3);
}

static void spi_slave_task(void *arg) {
  (void)arg;
  dbg_bus_idx = 0;
  init_spi_bus(dbg_bus_idx);

  for (;;) {
    spi_host_device_t host = (dbg_bus_idx == 0) ? SPI3_HOST : SPI2_HOST;
    xSemaphoreTake(spi_mutex, portMAX_DELAY);
    prepare_next_tx();
    xSemaphoreGive(spi_mutex);

    static spi_slave_transaction_t spi_trans;
    memset(&spi_trans, 0, sizeof(spi_trans));
    spi_trans.length = WIFI_BUFFER_SIZE * 8;
    spi_trans.tx_buffer = spi_tx_buf;
    spi_trans.rx_buffer = spi_rx_buf;

    esp_err_t ret = spi_slave_transmit(host, &spi_trans, portMAX_DELAY);
    if (ret != ESP_OK) {
      dbg_spi_tmo++;
    } else {
      dbg_rx_total++;
      // Advance retry/ACK state ONLY after spi_slave_transmit actually completed
      xSemaphoreTake(spi_mutex, portMAX_DELAY);
      if (armed_start_sent) {
        dbg_tx_09++;
        spi_upload_start_wait = 4;
      } else if (armed_chunk_sent) {
        dbg_tx_0a++;
        if (spi_upload_v13) {
          if (spi_last_sent_chunk == spi_chunk_id) dbg_chunk_retries++;
          spi_last_sent_chunk = spi_chunk_id;
          // Keep spi_chunk_ready = true until Marlin V13 ACKs acked >= spi_chunk_id via 0x0C!
        } else {
          spi_chunk_ready = false;
        }
      } else if (armed_end_sent) {
        dbg_tx_0b++;
        spi_upload_end_pending = false;
      } else if (armed_gcode_sent) {
        dbg_tx_07++;
        if (gcode_retries == 12) push_console("SPI 发送: " + pending_gcode);
        if (gcode_retries > 0) gcode_retries--;
        gcode_wait_frames = 1;
        if (gcode_retries == 0) has_pending_gcode = false;
      } else if (armed_del_sent) {
        dbg_tx_07++;
        del_file_name = "";
      } else if (armed_files_sent) {
        dbg_tx_03++;
        if (req_file_list_retries > 0) req_file_list_retries--;
      }
      xSemaphoreGive(spi_mutex);
      bool frame_ok = false;
      if (spi_rx_buf[0] == 0xFF && spi_rx_buf[1] == 0xFF) {
        uint32_t sum = 0;
        for (size_t i = 0; i < WIFI_BUFFER_SIZE - 1; i++) sum += spi_rx_buf[i];
        if ((sum & 0xFF) == spi_rx_buf[WIFI_BUFFER_SIZE - 1]) {
          frame_ok = true;
          dbg_rx_valid++;
          uint8_t code = spi_rx_buf[2];
          dbg_last_code = code;
          if (code == 0x0E) {
            char wbuf[96];
            memcpy(wbuf, &spi_rx_buf[3], 95);
            wbuf[95] = 0;
            String ws = String(wbuf); ws.trim();
            if (ws == "REBOOT") {
              push_console("HMI: Rebooting ESP32...");
              delay(200);
              ESP.restart();
            } else if (ws == "AP") {
              push_console("HMI: Starting AP KaliOS-D3-Setup...");
              WiFi.mode(WIFI_AP_STA);
              WiFi.softAP("KaliOS-D3-Setup", "12345678");
            } else {
              int sep = ws.indexOf('|');
              if (sep > 0) {
                String s = ws.substring(0, sep), p = ws.substring(sep + 1);
                prefs.begin("wifi", false);
                prefs.putString("ssid", s);
                prefs.putString("pass", p);
                prefs.end();
                push_console("HMI: Saved WiFi SSID=" + s + ", rebooting...");
                delay(200);
                ESP.restart();
              }
            }
          } else if (code == 0x0D) {
            dbg_rx_0d++;
            char msg[256];
            memcpy(msg, &spi_rx_buf[3], 255);
            msg[255] = 0;
            xSemaphoreTake(spi_mutex, portMAX_DELAY);
            push_console(String(msg));
            has_pending_gcode = false;
            gcode_retries = 0;
            gcode_wait_frames = 0;
            xSemaphoreGive(spi_mutex);
          } else if (code == 0x0C) {
            dbg_rx_0c++;
            uint32_t v = ((uint32_t)spi_rx_buf[3] << 16) | ((uint32_t)spi_rx_buf[4] << 8) | spi_rx_buf[5];
            dbg_last_resend = v;
            xSemaphoreTake(spi_mutex, portMAX_DELAY);
            spi_upload_start = false;
            spi_upload_start_wait = 0;
            spi_upload_acked = true;
            if (spi_rx_buf[6] == 0xA5) {
              spi_upload_v13 = true;
              spi_upload_file_ok = (spi_rx_buf[7] == 1);
              spi_acked_block = v;
              if (spi_chunk_ready && v >= spi_chunk_id) {
                spi_chunk_ready = false;
              }
            } else {
              spi_upload_v13 = false;
            }
            xSemaphoreGive(spi_mutex);
          } else if (code == 0x03) {
            dbg_rx_03++;
            char fl[512];
            memcpy(fl, &spi_rx_buf[3], 511);
            fl[511] = 0;
            xSemaphoreTake(spi_mutex, portMAX_DELAY);
            file_list_raw = String(fl);
            req_file_list_retries = 0;
            xSemaphoreGive(spi_mutex);
          } else if (code == 0x07) {
            const uint8_t *r = &spi_rx_buf[3];
            float x   = ((int16_t)((r[0] << 8) | r[1]) - 1000) / 10.0f;
            float y   = (int16_t)((r[2] << 8) | r[3]) / 10.0f;
            float z   = (int16_t)((r[4] << 8) | r[5]) / 10.0f;
            float t0t = ((uint16_t)((r[6] << 8) | r[7])) / 100.0f;
            float t0c = ((uint16_t)((r[8] << 8) | r[9])) / 100.0f;
            float t1t = ((uint16_t)((r[10] << 8) | r[11])) / 100.0f;
            float t1c = ((uint16_t)((r[12] << 8) | r[13])) / 100.0f;
            float bdt = ((uint16_t)((r[14] << 8) | r[15])) / 100.0f;
            float bdc = ((uint16_t)((r[16] << 8) | r[17])) / 100.0f;
            uint8_t fan = r[18];
            uint16_t fr = (uint16_t)r[19] | ((uint16_t)r[33] << 8);
            uint8_t pst = r[20];
            uint8_t prg = r[21];
            uint8_t act = r[22];
            uint8_t sd_ok = r[34] ? 1 : 0;
            float e0s = ((uint32_t)((r[36] << 16) | (r[37] << 8) | r[38])) / 100.0f;
            float e1s = ((uint32_t)((r[39] << 16) | (r[40] << 8) | r[41])) / 100.0f;
            if (e0s < 10.0f || e0s > 2000.0f) e0s = 395.0f;
            if (e1s < 10.0f || e1s > 2000.0f) e1s = 395.0f;
            char buf[220];
            snprintf(buf, sizeof(buf),
              "%.1f|%.1f|%.1f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%u|%u|%u|%u|%u|%u|0|0|0|0|0||%d|%u|%d|%.2f|%.2f|D3",
              x, y, z, t0t, t0c, t1t, t1c, bdt, bdc, prg, fr,
              (pst == 1 ? 1U : 0U), (pst == 2 ? 1U : 0U), act, fan,
              (t0t > 0 ? 1 : 0), sd_ok, (bdt > 0 ? 1 : 0), e0s, e1s);
            xSemaphoreTake(spi_mutex, portMAX_DELAY);
            live_status = String(buf);
            xSemaphoreGive(spi_mutex);
          }
        }
      }
      static uint8_t consec_bad = 0;
      if (frame_ok) {
        consec_bad = 0;
      } else {
        dbg_rx_bad++;
        if (++consec_bad >= 30) {
          consec_bad = 0;
          spi_slave_free(host);
          vTaskDelay(pdMS_TO_TICKS(5));
          init_spi_bus(dbg_bus_idx);
        }
      }
    }
  }
}

static void handleRoot() {
  server.sendHeader("Content-Encoding", "gzip");
  server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  server.send_P(200, "text/html; charset=utf-8", (const char *)MAINSAIL_HTML_GZ, MAINSAIL_HTML_GZ_LEN);
}

static void handleSlicerJs() {
  server.sendHeader("Content-Encoding", "gzip");
  server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  server.send_P(200, "application/javascript; charset=utf-8", (const char *)SLICER_JS_GZ, SLICER_JS_GZ_LEN);
}

static void handleStatus() {
  if (server.hasArg("gcode")) {
    String g = server.arg("gcode");
    g.replace("\r\n", "\n");
    g.replace("\n", " | ");
    xSemaphoreTake(spi_mutex, portMAX_DELAY);
    gcode_q_push(g);
    xSemaphoreGive(spi_mutex);
  }
  xSemaphoreTake(spi_mutex, portMAX_DELAY);
  String out = live_status;
  xSemaphoreGive(spi_mutex);
  server.send(200, "text/plain", out);
}

static void handleConsole() {
  uint32_t since = server.hasArg("since") ? (uint32_t)server.arg("since").toInt() : 0;
  xSemaphoreTake(spi_mutex, portMAX_DELAY);
  uint32_t cur = console_seq;
  uint32_t start = (cur > CONSOLE_CAP) ? (cur - CONSOLE_CAP) : 0;
  if (since > start) start = since;
  String json = "{\"seq\":" + String(cur) + ",\"lines\":[";
  bool first = true;
  for (uint32_t i = start; i < cur; i++) {
    if (!first) json += ",";
    first = false;
    String s = console_ring[i % CONSOLE_CAP];
    s.replace("\\", "\\\\");
    s.replace("\"", "\\\"");
    s.replace("\r", "");
    s.replace("\n", " ");
    json += "\"" + s + "\"";
  }
  json += "]}";
  xSemaphoreGive(spi_mutex);
  server.send(200, "application/json", json);
}

static void handleFiles() {
  if (server.hasArg("del")) {
    String dn = server.arg("del");
    xSemaphoreTake(spi_mutex, portMAX_DELAY);
    remove_recorded_file(dn);
    del_file_name = dn;
    xSemaphoreGive(spi_mutex);
  }
  xSemaphoreTake(spi_mutex, portMAX_DELAY);
  req_file_list_retries = 8;
  // Build deduplicated JSON array: prefer known uploaded sizes in file_recs[], append any extra SD entries from file_list_raw
  String json = "[";
  bool first = true;
  auto emit_item = [&](const String &name, uint32_t sz) {
    if (!name.length()) return;
    String esc = name;
    esc.replace("\\", "\\\\");
    esc.replace("\"", "\\\"");
    if (!first) json += ",";
    first = false;
    json += "{\"name\":\"" + esc + "\",\"size\":" + String(sz) + "}";
  };
  for (int i = 0; i < file_rec_count; i++) {
    emit_item(file_recs[i].name, file_recs[i].size);
  }
  String fl = file_list_raw;
  int pos = 0;
  while (pos < (int)fl.length()) {
    int nl = fl.indexOf('\n', pos);
    if (nl < 0) nl = fl.length();
    String line = fl.substring(pos, nl); line.trim();
    pos = nl + 1;
    if (!line.length()) continue;
    int col = line.indexOf(':');
    String nm = (col > 0) ? line.substring(0, col) : line;
    if (nm.indexOf('.') < 0) continue; // skip directory names like USER
    uint32_t sz = (col > 0) ? (uint32_t)line.substring(col + 1).toInt() : 0;
    bool dup = false;
    for (int i = 0; i < file_rec_count; i++) {
      if (file_recs[i].name.equalsIgnoreCase(nm)) { dup = true; break; }
    }
    if (!dup) emit_item(nm, sz);
  }
  json += "]";
  if (server.hasArg("raw")) {
    String rawEsc = file_list_raw;
    rawEsc.replace("\\", "\\\\");
    rawEsc.replace("\"", "\\\"");
    rawEsc.replace("\r", "");
    rawEsc.replace("\n", "\\n");
    json = "{\"sd_raw\":\"" + rawEsc + "\",\"nvs\":" + json + "}";
  }
  xSemaphoreGive(spi_mutex);
  server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  server.send(200, "application/json", json);
}

static void handleWifi() {
  if (server.method() == HTTP_POST) {
    String ssid = server.arg("ssid");
    String pass = server.arg("pass");
    if (ssid.length() > 0) {
      prefs.begin("wifi", false);
      prefs.putString("ssid", ssid);
      prefs.putString("pass", pass);
      prefs.end();
      server.send(200, "text/plain", "WiFi saved, rebooting...");
      delay(300);
      ESP.restart();
      return;
    }
  }
  prefs.begin("wifi", true);
  String cur_ssid = prefs.getString("ssid", "");
  prefs.end();
  cur_ssid.replace("\\", "\\\\");
  cur_ssid.replace("\"", "\\\"");
  const bool sta = (WiFi.status() == WL_CONNECTED);
  const String ip = sta ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  String json = "{\"ssid\":\"" + cur_ssid + "\",\"ip\":\"" + ip + "\",\"rssi\":" + String(sta ? WiFi.RSSI() : 0) + ",\"mode\":\"" + String(sta ? "STA" : "AP") + "\"}";
  server.send(200, "application/json", json);
}


static uint8_t  up_accum[1016];
static uint16_t up_accum_len = 0;
static uint16_t spi_upload_chunk_cap = 500;

static bool flush_spi_chunk() {
  if (up_accum_len == 0) return true;
  uint32_t t0 = millis();
  while (spi_chunk_ready && millis() - t0 < 10000) { delay(2); }
  if (spi_chunk_ready) return false;
  xSemaphoreTake(spi_mutex, portMAX_DELAY);
  spi_chunk_id++;
  spi_chunk_len = up_accum_len;
  memset(spi_chunk_buf, 0, sizeof(spi_chunk_buf));
  memcpy(spi_chunk_buf, up_accum, up_accum_len);
  spi_chunk_ready = true;
  xSemaphoreGive(spi_mutex);
  up_accum_len = 0;
  // Wait for Marlin V13 stop-and-wait ACK (acked >= spi_chunk_id) before accepting next chunk
  t0 = millis();
  while (spi_chunk_ready && millis() - t0 < 10000) { delay(2); }
  return !spi_chunk_ready;
}

static void handleUploadDone() {
  if (spi_upload_failed || !spi_upload_acked) {
    String why = spi_upload_fail_reason.length() ? spi_upload_fail_reason : "0x09 start not acknowledged";
    String msg = "上传失败: " + spi_upload_name + " (" + why + ")";
    push_console(msg);
    server.send(500, "text/plain; charset=utf-8", msg);
    return;
  }
  String msg = "上传完成: " + spi_upload_name + " (" + String(spi_upload_sent) + " bytes)";
  push_console(msg);
  server.send(200, "text/plain; charset=utf-8", msg);
}

static void handleUploadData() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    String fn = to_83_gcode_name(up.filename);
    xSemaphoreTake(spi_mutex, portMAX_DELAY);
    spi_upload_name = fn;
    spi_upload_total = server.hasArg("size") ? (uint32_t)server.arg("size").toInt() : 0;
    spi_upload_sent = 0;
    spi_chunk_id = 0;
    spi_chunk_ready = false;
    spi_upload_end_pending = false;
    spi_upload_start_wait = 0;
    spi_upload_acked = false;
    spi_upload_failed = false;
    spi_upload_fail_reason = "";
    spi_uploading_now = true;
    spi_upload_start = true;
    // V13 uses a 4-byte aligned SDIO bounce buffer so full 1016 B chunks are safe for all files
    spi_upload_chunk_cap = 1016;
    up_accum_len = 0;
    spi_acked_block = 0;
    spi_upload_v13 = false;
    spi_upload_file_ok = false;
    spi_last_sent_chunk = 0;
    dbg_chunk_retries = 0;
    dbg_tx_09 = 0;
    dbg_tx_0a = 0;
    dbg_tx_0b = 0;
    dbg_rx_0c = 0;
    dbg_last_resend = 0;
    xSemaphoreGive(spi_mutex);
    push_console("开始传输到主板SD: " + fn);
    // Wait up to 3.5s for Marlin to acknowledge 0x09 with 0x0C!
    uint32_t t0 = millis();
    while (spi_upload_start && !spi_upload_acked && millis() - t0 < 3500) { delay(10); }
    if (!spi_upload_acked) {
      xSemaphoreTake(spi_mutex, portMAX_DELAY);
      spi_upload_start = false;
      spi_upload_start_wait = 0;
      spi_uploading_now = false;
      spi_upload_failed = true;
      spi_upload_fail_reason = "0x09 start ACK timeout";
      xSemaphoreGive(spi_mutex);
    } else if (!spi_upload_v13) {
      xSemaphoreTake(spi_mutex, portMAX_DELAY);
      spi_uploading_now = false;
      spi_upload_failed = true;
      spi_upload_fail_reason = "need Marlin V13 (SDACK)";
      xSemaphoreGive(spi_mutex);
    } else if (!spi_upload_file_ok) {
      xSemaphoreTake(spi_mutex, portMAX_DELAY);
      spi_uploading_now = false;
      spi_upload_failed = true;
      spi_upload_fail_reason = "Marlin failed to open SD file";
      xSemaphoreGive(spi_mutex);
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (spi_upload_failed) return;
    size_t pos = 0;
    while (pos < up.currentSize) {
      size_t take = min((size_t)(spi_upload_chunk_cap - up_accum_len), up.currentSize - pos);
      memcpy(up_accum + up_accum_len, up.buf + pos, take);
      up_accum_len += take;
      pos += take;
      spi_upload_sent += take;
      if (up_accum_len == spi_upload_chunk_cap) {
        if (!flush_spi_chunk()) {
          spi_upload_failed = true;
          spi_upload_fail_reason = "chunk flush timeout";
          return;
        }
      }
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (!spi_upload_failed && !flush_spi_chunk()) {
      spi_upload_failed = true;
      spi_upload_fail_reason = "final chunk flush timeout";
    }
    if (spi_upload_failed) {
      xSemaphoreTake(spi_mutex, portMAX_DELAY);
      spi_uploading_now = false;
      spi_upload_end_pending = true; // ask Marlin to close partial handle safely
      xSemaphoreGive(spi_mutex);
      return;
    }
    xSemaphoreTake(spi_mutex, portMAX_DELAY);
    spi_upload_end_pending = true;
    spi_uploading_now = false;
    xSemaphoreGive(spi_mutex);
    uint32_t t0 = millis();
    while ((spi_upload_end_pending || dbg_last_code != 0x07) && millis() - t0 < 4000) { delay(10); }
    if (spi_upload_end_pending) {
      spi_upload_failed = true;
      spi_upload_fail_reason = "0x0B end timeout";
    } else if (spi_upload_acked && spi_upload_sent > 0) {
      xSemaphoreTake(spi_mutex, portMAX_DELAY);
      record_uploaded_file(spi_upload_name, spi_upload_sent);
      xSemaphoreGive(spi_mutex);
    }
  }
}

static void handleUpdateDone() {
  server.send(200, "text/plain", Update.hasError() ? "FAIL" : "OK");
  delay(250);
  if (!Update.hasError()) ESP.restart();
}

static void handleUpdateUpload() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    Update.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    Update.end(true);
  }
}

void setup() {
  Serial.begin(115200);
  spi_mutex = xSemaphoreCreateMutex();
  load_file_recs();

  prefs.begin("wifi", true);
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  prefs.end();

  WiFi.mode(WIFI_STA);
  if (ssid.length() > 0) {
    WiFi.begin(ssid.c_str(), pass.c_str());
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 12000) delay(200);
  }
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP("KaliOS-D3-Setup", "12345678");
  }

  gcode_cmd_seq = (esp_random() & 0x7FFFFF) + 100;
  xTaskCreatePinnedToCore(spi_slave_task, "spi_slv", 4096, nullptr, 3, nullptr, 1);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/slicer.js", HTTP_GET, handleSlicerJs);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/console", HTTP_GET, handleConsole);
  server.on("/files", HTTP_GET, handleFiles);
  server.on("/wifi", HTTP_ANY, handleWifi);
  server.on("/debug", HTTP_GET, [](){ char b[400]; snprintf(b, sizeof(b), "rx_tot=%lu rx_ok=%lu bad=%lu r0d=%lu code=0x%02X up_s=%d up_n=%d seq=%lu tx07=%lu tx03=%lu r03=%lu tmo=%lu tx09=%lu tx0a=%lu tx0b=%lu r0c=%lu ack=%lu cret=%lu v13=%d", (unsigned long)dbg_rx_total, (unsigned long)dbg_rx_valid, (unsigned long)dbg_rx_bad, (unsigned long)dbg_rx_0d, dbg_last_code, (int)spi_upload_start, (int)spi_uploading_now, (unsigned long)gcode_cmd_seq, (unsigned long)dbg_tx_07, (unsigned long)dbg_tx_03, (unsigned long)dbg_rx_03, (unsigned long)dbg_spi_tmo, (unsigned long)dbg_tx_09, (unsigned long)dbg_tx_0a, (unsigned long)dbg_tx_0b, (unsigned long)dbg_rx_0c, (unsigned long)spi_acked_block, (unsigned long)dbg_chunk_retries, (int)spi_upload_v13); server.send(200, "text/plain", b); });
  server.on("/reboot", HTTP_GET, [](){ server.send(200, "text/plain", "Rebooting..."); delay(200); ESP.restart(); });
  server.on("/upload", HTTP_POST, handleUploadDone, handleUploadData);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.begin();
}

void loop() {
  server.handleClient();
  delay(2);
}
