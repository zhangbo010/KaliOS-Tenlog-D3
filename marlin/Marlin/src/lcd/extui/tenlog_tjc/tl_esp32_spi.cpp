/**
 * Tenlog MB1 V3.0 (HC32F460) <-> ESP32-WROOM-32 Hardware SPI Bridge + Wireless OTA
 * SPI1: SCK=PA6, MOSI=PA7, MISO=PB0, CS(NSS)=PB1 (Mode 0, 8-bit, Master)
 * Compatible with Tenlog ESP32 WiFi V1.2.7 AND Tenlog-ESP32-Mainsail firmware.
 * Uploading "firmware.bin" writes to SD /user/firmware.bin and reboots into bootloader for wireless OTA!
 */
#include "../../../inc/MarlinConfigPre.h"

#if ENABLED(EXTENSIBLE_UI)

#include "../ui_api.h"
#include "../../../MarlinCore.h"
#include "../../../sd/cardreader.h"
#include "../../../module/endstops.h"
#include "../../../module/planner.h"
#include "../../../module/motion.h"
#include "../../../module/temperature.h"
#include "../../../gcode/parser.h"
#if HAS_MULTI_EXTRUDER
  #include "../../../module/tool_change.h"
#endif
#if HAS_FILAMENT_SENSOR
  #include "../../../feature/runout.h"
#endif
#if ENABLED(FWRETRACT)
  #include "../../../feature/fwretract.h"
#endif
#include "../../../HAL/shared/Delay.h"
#include <hc32_ddl.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

extern void handle_tjc_line(char *line);
extern void tjc_send(const char *s);
extern bool tjc_is_quiet();
extern void tjc_diag_run(const char *arg, char *out, size_t out_sz);
extern void tjc_mark_settings_dirty();

#define WIFI_BUFFER_SIZE      1024
#define WIFI_MSG_LENGTH       (WIFI_BUFFER_SIZE - 4)
#define WIFI_FILE_DATA_LENGTH (WIFI_MSG_LENGTH - 4)

#define SPI1_SCK_PORT         PortA
#define SPI1_SCK_PIN          Pin06
#define SPI1_MOSI_PORT        PortA
#define SPI1_MOSI_PIN         Pin07
#define SPI1_MISO_PORT        PortB
#define SPI1_MISO_PIN         Pin00
#define SPI1_NSS_PORT         PortB
#define SPI1_NSS_PIN          Pin01

static inline void wifi_nss_high() { PORT_SetBits(SPI1_NSS_PORT, SPI1_NSS_PIN); }
static inline void wifi_nss_low()  { PORT_ResetBits(SPI1_NSS_PORT, SPI1_NSS_PIN); }

static uint8_t spi_tx[WIFI_BUFFER_SIZE];
static uint8_t spi_rx[WIFI_BUFFER_SIZE];
static uint8_t sd_align_buf[1024] __attribute__((aligned(4)));
static uint8_t wifi_status[WIFI_MSG_LENGTH];

static bool     wifi_inited = false;
static bool     file_uploading = false;
static bool     file_writing = false;
static bool     is_ota_firmware = false;
static uint32_t ota_total_size = 0;
static uint32_t ota_bytes_written = 0;
static uint32_t recv_block_id = 0;
static uint32_t resend_block_id = 0;
static uint32_t old_block_id = 0;
static uint32_t block_count = 0;
static millis_t last_wifi_ms = 0;
static char     wifi_ip_str[32] = "";
static bool     wifi_reconnecting = false;
static bool     wifi_ap_notified = false;
static char     wifi_reply_buf[256] = "";
static bool     wifi_reply_pending = false;
static char     wifi_cfg_buf[96] = "";
static bool     wifi_cfg_pending = false;
static char     wifi_files_buf[512] = "";
static bool     wifi_files_pending = false;
static uint32_t last_wifi_cmd_seq = 0;

static void spi_fmt_fix(char *dst, const size_t sz, const float v, const uint8_t dec) {
  int32_t scale = 100;
  if (dec == 1) scale = 10;
  else if (dec >= 3) scale = 1000;
  const int32_t scaled = (int32_t)lroundf(v * (float)scale);
  const bool neg = (scaled < 0);
  const uint32_t mag = neg ? (uint32_t)(-scaled) : (uint32_t)scaled;
  const uint32_t ip = mag / (uint32_t)scale;
  const uint32_t fp = mag % (uint32_t)scale;
  const char *sign = neg ? "-" : "";
  if (dec == 1) snprintf(dst, sz, "%s%lu.%lu", sign, (unsigned long)ip, (unsigned long)fp);
  else if (dec >= 3) snprintf(dst, sz, "%s%lu.%03lu", sign, (unsigned long)ip, (unsigned long)fp);
  else snprintf(dst, sz, "%s%lu.%02lu", sign, (unsigned long)ip, (unsigned long)fp);
}

static void tl_format_cfg(const uint8_t part, char *out, const size_t out_sz) {
  if (part == 1) {
    char sx[12], sy[12], sz[12], se0[12], se1[12];
    char fx[12], fy[12], fz[12], fe0[12], fe1[12];
    char ms[12], mt[12], mj[12], mz[12];
    const uint8_t e1_idx = (DISTINCT_E > 1) ? E_AXIS_N(1) : E_AXIS;
    spi_fmt_fix(sx, sizeof(sx), planner.settings.axis_steps_per_mm[X_AXIS], 2);
    spi_fmt_fix(sy, sizeof(sy), planner.settings.axis_steps_per_mm[Y_AXIS], 2);
    spi_fmt_fix(sz, sizeof(sz), planner.settings.axis_steps_per_mm[Z_AXIS], 2);
    spi_fmt_fix(se0, sizeof(se0), planner.settings.axis_steps_per_mm[E_AXIS], 2);
    spi_fmt_fix(se1, sizeof(se1), planner.settings.axis_steps_per_mm[e1_idx], 2);
    spi_fmt_fix(fx, sizeof(fx), planner.settings.max_feedrate_mm_s[X_AXIS], 1);
    spi_fmt_fix(fy, sizeof(fy), planner.settings.max_feedrate_mm_s[Y_AXIS], 1);
    spi_fmt_fix(fz, sizeof(fz), planner.settings.max_feedrate_mm_s[Z_AXIS], 1);
    spi_fmt_fix(fe0, sizeof(fe0), planner.settings.max_feedrate_mm_s[E_AXIS], 1);
    spi_fmt_fix(fe1, sizeof(fe1), planner.settings.max_feedrate_mm_s[e1_idx], 1);
    spi_fmt_fix(ms, sizeof(ms), planner.settings.min_feedrate_mm_s, 2);
    spi_fmt_fix(mt, sizeof(mt), planner.settings.min_travel_feedrate_mm_s, 2);
    spi_fmt_fix(mj, sizeof(mj), TERN(HAS_JUNCTION_DEVIATION, planner.junction_deviation_mm, 0.0f), 3);
    spi_fmt_fix(mz, sizeof(mz), TERN(HAS_MULTI_EXTRUDER, toolchange_settings.z_raise, 0.0f), 2);
    #if ENABLED(DUAL_X_CARRIAGE)
      const int idex_m = (int)Motion::idex_mode;
    #else
      const int idex_m = 1;
    #endif
    snprintf(out, out_sz,
      "CFG1|m92=%s,%s,%s,%s,%s|m203=%s,%s,%s,%s,%s|m201=%lu,%lu,%lu,%lu,%lu|m204=%ld,%ld,%ld|m205=%lu,%s,%s,%s|m217=%s|m605=%d",
      sx, sy, sz, se0, se1,
      fx, fy, fz, fe0, fe1,
      (unsigned long)planner.settings.max_acceleration_mm_per_s2[X_AXIS],
      (unsigned long)planner.settings.max_acceleration_mm_per_s2[Y_AXIS],
      (unsigned long)planner.settings.max_acceleration_mm_per_s2[Z_AXIS],
      (unsigned long)planner.settings.max_acceleration_mm_per_s2[E_AXIS],
      (unsigned long)planner.settings.max_acceleration_mm_per_s2[e1_idx],
      (long)lroundf(planner.settings.acceleration),
      (long)lroundf(planner.settings.retract_acceleration),
      (long)lroundf(planner.settings.travel_acceleration),
      (unsigned long)planner.settings.min_segment_time_us,
      ms, mt, mj, mz, idex_m);
  } else {
    char ox[12], oy[12], oz[12], hx[12], hy[12], hz[12], z2[12];
    char pp[12], pi[12], pd[12], dia[12];
    char rl[12], rf[12], rz[12], re[12], rrf[12];
    #if HAS_HOTEND_OFFSET
      spi_fmt_fix(ox, sizeof(ox), Motion::hotend_offset[1].x, 2);
      spi_fmt_fix(oy, sizeof(oy), Motion::hotend_offset[1].y, 2);
      spi_fmt_fix(oz, sizeof(oz), Motion::hotend_offset[1].z, 2);
    #else
      strcpy(ox, "0.00"); strcpy(oy, "0.00"); strcpy(oz, "0.00");
    #endif
    spi_fmt_fix(hx, sizeof(hx), Motion::home_offset.x, 2);
    spi_fmt_fix(hy, sizeof(hy), Motion::home_offset.y, 2);
    spi_fmt_fix(hz, sizeof(hz), Motion::home_offset.z, 2);
    #if ENABLED(Z_MULTI_ENDSTOPS)
      spi_fmt_fix(z2, sizeof(z2), endstops.z2_endstop_adj, 2);
    #else
      strcpy(z2, "0.00");
    #endif
    #if ENABLED(PIDTEMP)
      spi_fmt_fix(pp, sizeof(pp), thermalManager.temp_hotend[0].pid.p(), 2);
      spi_fmt_fix(pi, sizeof(pi), thermalManager.temp_hotend[0].pid.i(), 2);
      spi_fmt_fix(pd, sizeof(pd), thermalManager.temp_hotend[0].pid.d(), 2);
    #else
      strcpy(pp, "0.00"); strcpy(pi, "0.00"); strcpy(pd, "0.00");
    #endif
    const int ro = TERN(HAS_FILAMENT_SENSOR, (runout.enabled ? 1 : 0), 0);
    #if DISABLED(NO_VOLUMETRICS)
      const int vol = parser.volumetric_enabled ? 1 : 0;
      spi_fmt_fix(dia, sizeof(dia), planner.filament_size[0], 2);
    #else
      const int vol = 0; strcpy(dia, "1.75");
    #endif
    #if ENABLED(FWRETRACT)
      spi_fmt_fix(rl, sizeof(rl), fwretract.settings.retract_length, 2);
      spi_fmt_fix(rf, sizeof(rf), fwretract.settings.retract_feedrate_mm_s, 1);
      spi_fmt_fix(rz, sizeof(rz), fwretract.settings.retract_zraise, 2);
      spi_fmt_fix(re, sizeof(re), fwretract.settings.retract_recover_extra, 2);
      spi_fmt_fix(rrf, sizeof(rrf), fwretract.settings.retract_recover_feedrate_mm_s, 1);
      const int ar = TERN(FWRETRACT_AUTORETRACT, (fwretract.autoretract_enabled ? 1 : 0), 0);
    #else
      strcpy(rl, "0.00"); strcpy(rf, "35.0"); strcpy(rz, "0.00");
      strcpy(re, "0.00"); strcpy(rrf, "25.0"); const int ar = 0;
    #endif
    snprintf(out, out_sz,
      "CFG2|m218=%s,%s,%s|m206=%s,%s,%s|m666=%s|m301=%s,%s,%s|m412=%d|m200=%d,%s|m207=%s,%s,%s|m208=%s,%s|m209=%d",
      ox, oy, oz, hx, hy, hz, z2, pp, pi, pd, ro, vol, dia, rl, rf, rz, re, rrf, ar);
  }
}

static void wifi_queue_reply(const char *msg) {
  strncpy(wifi_reply_buf, msg, sizeof(wifi_reply_buf) - 1);
  wifi_reply_buf[sizeof(wifi_reply_buf) - 1] = '\0';
  wifi_reply_pending = true;
}

const char* tl_esp32_get_ip() {
  return wifi_ip_str[0] ? wifi_ip_str : "Not Connected";
}

void tl_esp32_send_wifi_cfg(const char *payload) {
  strncpy(wifi_cfg_buf, payload, sizeof(wifi_cfg_buf) - 1);
  wifi_cfg_buf[sizeof(wifi_cfg_buf) - 1] = '\0';
  wifi_ip_str[0] = '\0';
  wifi_reconnecting = true;
  wifi_ap_notified = false;
  wifi_cfg_pending = true;
}


static uint8_t spi1_rw(uint8_t data) {
  uint32_t guard = 50000;
  while (Reset == SPI_GetFlag(M4_SPI1, SpiFlagSendBufferEmpty) && --guard) {}
  SPI_SendData8(M4_SPI1, data);
  guard = 50000;
  while (Reset == SPI_GetFlag(M4_SPI1, SpiFlagReceiveBufferFull) && --guard) {}
  return SPI_ReceiveData8(M4_SPI1);
}

void tl_esp32_init() {
  stc_port_init_t port_cfg;
  MEM_ZERO_STRUCT(port_cfg);
  port_cfg.enPinMode = Pin_Mode_Out;
  PORT_Init(SPI1_NSS_PORT, SPI1_NSS_PIN, &port_cfg);
  PORT_Init(SPI1_MOSI_PORT, SPI1_MOSI_PIN, &port_cfg);
  PORT_Init(SPI1_SCK_PORT, SPI1_SCK_PIN, &port_cfg);
  MEM_ZERO_STRUCT(port_cfg);
  port_cfg.enPinMode = Pin_Mode_In;
  PORT_Init(SPI1_MISO_PORT, SPI1_MISO_PIN, &port_cfg);
  wifi_nss_high();

  PWC_Fcg1PeriphClockCmd(PWC_FCG1_PERIPH_SPI1, Enable);
  PORT_SetFunc(SPI1_SCK_PORT,  SPI1_SCK_PIN,  Func_Spi1_Sck,  Disable);
  PORT_SetFunc(SPI1_MOSI_PORT, SPI1_MOSI_PIN, Func_Spi1_Mosi, Disable);
  PORT_SetFunc(SPI1_MISO_PORT, SPI1_MISO_PIN, Func_Spi1_Miso, Disable);

  stc_spi_init_t spi_cfg;
  MEM_ZERO_STRUCT(spi_cfg);
  spi_cfg.enClkDiv                 = SpiClkDiv16;
  spi_cfg.enFrameNumber            = SpiFrameNumber1;
  spi_cfg.enDataLength             = SpiDataLengthBit8;
  spi_cfg.enFirstBitPosition       = SpiFirstBitPositionMSB;
  spi_cfg.enSckPolarity            = SpiSckIdleLevelLow;
  spi_cfg.enSckPhase               = SpiSckOddSampleEvenChange;
  spi_cfg.enReadBufferObject       = SpiReadReceiverBuffer;
  spi_cfg.enWorkMode               = SpiWorkMode4Line;
  spi_cfg.enTransMode              = SpiTransFullDuplex;
  spi_cfg.enCommAutoSuspendEn      = Disable;
  spi_cfg.enModeFaultErrorDetectEn = Disable;
  spi_cfg.enParitySelfDetectEn     = Disable;
  spi_cfg.enParityEn               = Disable;
  spi_cfg.enParity                 = SpiParityEven;
  spi_cfg.enMasterSlaveMode        = SpiModeMaster;
  spi_cfg.stcDelayConfig.enSsSetupDelayOption   = SpiSsSetupDelayCustomValue;
  spi_cfg.stcDelayConfig.enSsSetupDelayTime     = SpiSsSetupDelaySck1;
  spi_cfg.stcDelayConfig.enSsHoldDelayOption    = SpiSsHoldDelayCustomValue;
  spi_cfg.stcDelayConfig.enSsHoldDelayTime      = SpiSsHoldDelaySck3;
  spi_cfg.stcDelayConfig.enSsIntervalTimeOption = SpiSsIntervalCustomValue;
  spi_cfg.stcDelayConfig.enSsIntervalTime       = SpiSsIntervalSck1PlusPck2;
  spi_cfg.stcSsConfig.enSsValidBit              = SpiSsValidChannel0;
  spi_cfg.stcSsConfig.enSs0Polarity             = SpiSsLowValid;

  SPI_Init(M4_SPI1, &spi_cfg);
  SPI_Cmd(M4_SPI1, Enable);
  wifi_inited = true;
  last_wifi_ms = millis();
}

static uint8_t parse_rx_code() {
  if (spi_rx[0] == 0xFF && spi_rx[1] == 0xFF) {
    uint8_t code = spi_rx[2];
    uint32_t sum = 0;
    for (uint16_t i = 0; i < WIFI_BUFFER_SIZE - 1; i++) sum += spi_rx[i];
    if ((uint8_t)(sum & 0xFF) == spi_rx[WIFI_BUFFER_SIZE - 1]) return code;
  }
  return 0;
}

static void handle_rx_packet() {
  const uint8_t code = parse_rx_code();
  if (!code) return;
  const uint8_t *ret = &spi_rx[3];

  if (code == 0x06) {
    // IP address from ESP32 (push when IP changes or recovering from reconnect/AP)
    if (ret[0] >= '0' && ret[0] <= '9') {
      char new_ip[32];
      strncpy(new_ip, (const char *)ret, sizeof(new_ip) - 1);
      new_ip[sizeof(new_ip) - 1] = '\0';
      if (strcmp(new_ip, wifi_ip_str) != 0 || wifi_reconnecting || wifi_ap_notified) {
        strcpy(wifi_ip_str, new_ip);
        wifi_reconnecting = false;
        wifi_ap_notified = false;
        if (!tjc_is_quiet()) {
          char cmd[80];
          snprintf(cmd, sizeof(cmd), "wifi.tIP.txt=\"%s\"", wifi_ip_str);
          tjc_send(cmd);
          snprintf(cmd, sizeof(cmd), "settings.tIP.txt=\"%s\"", wifi_ip_str);
          tjc_send(cmd);
          snprintf(cmd, sizeof(cmd), "wifi.tMsg.txt=\"Connected: %s\"", wifi_ip_str);
          tjc_send(cmd);
        }
      }
    }
  }
  else if (code == 0x08) {
    // ESP32 disconnected / AP fallback mode
    if (!wifi_ap_notified) {
      wifi_ap_notified = true;
      wifi_reconnecting = false;
      strcpy(wifi_ip_str, "192.168.4.1 (AP)");
      if (!tjc_is_quiet()) {
        tjc_send("wifi.tIP.txt=\"192.168.4.1 (AP)\"");
        tjc_send("settings.tIP.txt=\"192.168.4.1 (AP)\"");
        tjc_send("wifi.tMsg.txt=\"WiFi Fail -> AP: KaliOS-D3-Setup\"");
      }
    }
  }
  else if (code == 0x07) {
    static char wifi_cmd_buf[256];
    strncpy(wifi_cmd_buf, (const char *)ret, sizeof(wifi_cmd_buf) - 1);
    wifi_cmd_buf[sizeof(wifi_cmd_buf) - 1] = '\0';
    char *cmd = wifi_cmd_buf;
    // Optional "#<seq>:" dedup prefix from ESP32 -> 100% immune to SPI retries!
    if (cmd[0] == '#') {
      char *colon = strchr(cmd, ':');
      if (colon) {
        uint32_t seq = (uint32_t)strtoul(cmd + 1, nullptr, 10);
        cmd = colon + 1;
        if (seq != 0 && seq == last_wifi_cmd_seq) {
          return; // Already executed this exact command!
        }
        last_wifi_cmd_seq = seq;
      }
    }
    char rbuf[240];
    if (strncmp(cmd, "M115", 4) == 0) {
      snprintf(rbuf, sizeof(rbuf), "Marlin 2.1.3 (%s %s) TENLOG D3 IDEX V13 [DIRECT_UART1+FIXEDFMT+BEEP+TLCFG+NOMOVE_T+SD03+SDACK]", __DATE__, __TIME__);
      wifi_queue_reply(rbuf);
    } else if (strncmp(cmd, "TL_CFG", 6) == 0) {
      const uint8_t part = (cmd[6] == ' ' && cmd[7] == '2') ? 2 : 1;
      tl_format_cfg(part, rbuf, sizeof(rbuf));
      wifi_queue_reply(rbuf);
    } else if (strncmp(cmd, "M503", 4) == 0) {
      tl_format_cfg(1, rbuf, sizeof(rbuf));
      wifi_queue_reply(rbuf);
    } else if (strncmp(cmd, "M990", 4) == 0) {
      tjc_diag_run(cmd + 4, rbuf, sizeof(rbuf));
      wifi_queue_reply(rbuf);
    } else if (strncmp(cmd, "M119", 4) == 0) {
      snprintf(rbuf, sizeof(rbuf),
        "M119 X_MIN:%s X_MAX:%s Y_MIN:%s Z_MIN(PC15):%s Z2_MIN(PC14):%s",
        (READ(X_MIN_PIN) == LOW) ? "TRIG" : "open",
        (READ(X_MAX_PIN) == LOW) ? "TRIG" : "open",
        (READ(Y_MIN_PIN) == LOW) ? "TRIG" : "open",
        (READ(Z_MIN_PIN) == LOW) ? "TRIG" : "open",
        (READ(Z2_MIN_PIN) == LOW) ? "TRIG" : "open");
      wifi_queue_reply(rbuf);
    } else if (strncmp(cmd, "M500", 4) == 0) {
      ExtUI::injectCommands(F("M500"));
      tjc_mark_settings_dirty();
      wifi_queue_reply("echo:Settings Stored (EEPROM M500 OK)");
    } else if (!strchr(cmd, '|') && (strncmp(cmd, "M92", 3) == 0 || strncmp(cmd, "M1021", 5) == 0 || strncmp(cmd, "M103", 4) == 0 || strncmp(cmd, "TL_", 3) == 0)) {
      handle_tjc_line(cmd);
      snprintf(rbuf, sizeof(rbuf), "ok (%.220s)", cmd);
      wifi_queue_reply(rbuf);
    } else {
      // Atomic multi-line inject: convert " | " to '\n' inside static buffer (never overwritten!)
      static char multi_buf[256];
      size_t out = 0;
      for (size_t i = 0; cmd[i] && out < sizeof(multi_buf) - 1; ) {
        if (cmd[i] == ' ' && cmd[i+1] == '|' && cmd[i+2] == ' ') {
          multi_buf[out++] = '\n';
          i += 3;
        } else {
          multi_buf[out++] = cmd[i++];
        }
      }
      multi_buf[out] = '\0';
      ExtUI::injectCommands(multi_buf);
      if (strstr(cmd, "M92") || strstr(cmd, "M206") || strstr(cmd, "M207") || strstr(cmd, "M208") ||
          strstr(cmd, "M209") || strstr(cmd, "M218") || strstr(cmd, "M290") || strstr(cmd, "M500") ||
          strstr(cmd, "M501") || strstr(cmd, "M502") || strstr(cmd, "M666") ||
          strstr(cmd, "T0") || strstr(cmd, "T1")) {
        tjc_mark_settings_dirty();
      }
      snprintf(rbuf, sizeof(rbuf), "ok (%.220s)", cmd);
      wifi_queue_reply(rbuf);
    }
  }
  else if (code == 0x09) {
    // Start file upload (G-code OR wireless OTA firmware.bin!)
    #if ENABLED(SDSUPPORT)
      if (!card.isMounted()) card.mount();
      file_uploading = true;
      recv_block_id = 0;
      resend_block_id = 0;
      old_block_id = 0;
      block_count = 0;
      ota_bytes_written = 0;
      ota_total_size = 0;

      uint8_t nlen = ret[0];
      if (nlen > 32) nlen = 32;
      char fname[36];
      memcpy(fname, &ret[1], nlen);
      fname[nlen] = '\0';

      // Optional 4-byte exact file size after filename (sent by our Mainsail ESP32)
      if (ret[1 + nlen] == 0xAA && ret[2 + nlen] == 0x55) {
        ota_total_size = ((uint32_t)ret[3 + nlen] << 24) |
                         ((uint32_t)ret[4 + nlen] << 16) |
                         ((uint32_t)ret[5 + nlen] << 8)  |
                         ((uint32_t)ret[6 + nlen]);
      }

      is_ota_firmware = (strcasecmp(fname, "firmware.bin") == 0 || strcasecmp(fname, "ota.bin") == 0);
      if (card.isFileOpen()) card.closefile();
      card.cdroot();
      if (is_ota_firmware) {
        // Ensure /user directory exists and write /user/firmware.bin for HC32 bootloader
        card.cd("user");
        card.removeFile("firmware.bin");
        card.openFileWrite("firmware.bin");
      } else {
        card.removeFile(fname);
        card.openFileWrite(fname);
      }
      file_writing = card.isFileOpen();
    #endif
  }
  else if (code == 0x0A) {
    // Receive file data block (V13 idempotent stop-and-wait ACK + 4-byte aligned SDIO buffer)
    #if ENABLED(SDSUPPORT)
      if (file_writing) {
        recv_block_id = ((uint32_t)ret[0] << 16) | ((uint32_t)ret[1] << 8) | ret[2];
        if (recv_block_id == old_block_id + 1) {
          uint16_t wlen = WIFI_FILE_DATA_LENGTH;
          if (is_ota_firmware) {
            if (ota_total_size > 0) {
              uint32_t remain = (ota_total_size > ota_bytes_written) ? (ota_total_size - ota_bytes_written) : 0;
              if (remain < wlen) wlen = (uint16_t)remain;
            }
          } else {
            // Trim trailing zeros for ASCII gcode uploads
            while (wlen > 0 && ret[4 + wlen - 1] == 0x00) wlen--;
          }
          if (wlen > 0) {
            memcpy(sd_align_buf, &ret[4], wlen);
            if (card.write(sd_align_buf, wlen) == (int16_t)wlen) {
              ota_bytes_written += wlen;
              old_block_id = recv_block_id;
              block_count++;
            }
          } else {
            old_block_id = recv_block_id;
          }
        }
        // Duplicate recv_block_id <= old_block_id is silently ignored (idempotent!)
      }
    #endif
  }
  else if (code == 0x0B) {
    // Finish file upload -> if wireless OTA firmware.bin, flush & reboot into bootloader!
    #if ENABLED(SDSUPPORT)
      if (file_writing) {
        card.closefile();
        delay(100);
        if (is_ota_firmware) {
          if (ota_total_size >= 32768 && ota_bytes_written == ota_total_size) {
            tjc_send("printing.tFile.txt=\"OTA OK, Rebooting...\"");
            delay(250);
            NVIC_SystemReset();
          } else {
            // Incomplete/corrupted OTA transfer -> delete partial file, DO NOT reboot!
            card.removeFile("firmware.bin");
            wifi_queue_reply("OTA ERR: size mismatch, aborted safely");
          }
        }
        card.cdroot();
      }
    #endif
    file_writing = false;
    file_uploading = false;
    is_ota_firmware = false;
  }
  else if (code == 0x03) {
    // Request root SD card file list (8.3 names, up to 16 entries)
    wifi_files_buf[0] = '\0';
    #if ENABLED(SDSUPPORT)
      if (!card.isMounted()) card.mount();
      if (card.isMounted()) {
        card.cdroot();
        size_t pos = 0;
        const uint16_t total = card.get_num_items();
        uint8_t added = 0;
        for (uint16_t i = 0; i < total && added < 16; i++) {
          card.filename[0] = '\0';
          card.selectFileByIndex(i);
          if (card.flag.filenameIsDir || !card.filename[0]) continue;
          const int n = snprintf(wifi_files_buf + pos, sizeof(wifi_files_buf) - pos, "%s:0\n", card.filename);
          if (n <= 0 || pos + (size_t)n >= sizeof(wifi_files_buf)) break;
          pos += (size_t)n;
          added++;
        }
      }
    #endif
    wifi_files_pending = true;
  }
}

static void wifi_tx_frame(uint8_t control_code) {
  memset(spi_tx, 0, sizeof(spi_tx));
  spi_tx[0] = 0xFF;
  spi_tx[1] = 0xFF;
  spi_tx[2] = control_code;

  if (control_code == 0x0D) {
    strncpy((char *)&spi_tx[3], wifi_reply_buf, WIFI_MSG_LENGTH - 1);
  } else if (control_code == 0x0E) {
    strncpy((char *)&spi_tx[3], wifi_cfg_buf, WIFI_MSG_LENGTH - 1);
  } else if (control_code == 0x03) {
    strncpy((char *)&spi_tx[3], wifi_files_buf, sizeof(wifi_files_buf) - 1);
  } else if (control_code == 0x07) {
    memcpy(&spi_tx[3], wifi_status, WIFI_MSG_LENGTH);
  } else if (control_code == 0x0C) {
    spi_tx[3] = (uint8_t)(old_block_id >> 16);
    spi_tx[4] = (uint8_t)(old_block_id >> 8);
    spi_tx[5] = (uint8_t)(old_block_id & 0xFF);
    spi_tx[6] = 0xA5; // V13 SDACK protocol marker
    spi_tx[7] = file_writing ? 1 : 0;
  }

  uint32_t sum = 0;
  for (uint16_t i = 0; i < WIFI_BUFFER_SIZE - 1; i++) sum += spi_tx[i];
  spi_tx[WIFI_BUFFER_SIZE - 1] = (uint8_t)(sum & 0xFF);

  memset(spi_rx, 0, sizeof(spi_rx));
  wifi_nss_low();
  for (uint16_t i = 0; i < WIFI_BUFFER_SIZE; i++) {
    spi_rx[i] = spi1_rw(spi_tx[i]);
  }
  wifi_nss_high();

  handle_rx_packet();
}

void tl_esp32_idle() {
  if (!wifi_inited) return;

  if (file_uploading) {
    const millis_t now = millis();
    if (now - last_wifi_ms < 12) return;
    wifi_tx_frame(0x0C);
    last_wifi_ms = millis(); // pace AFTER SDIO write finishes!
    return;
  }

  const millis_t now = millis();
  if (now - last_wifi_ms < 400) return;
  last_wifi_ms = now;
  if (wifi_cfg_pending) { wifi_cfg_pending = false; wifi_tx_frame(0x0E); return; }
  if (wifi_reply_pending) { wifi_reply_pending = false; wifi_tx_frame(0x0D); return; }
  if (wifi_files_pending) { wifi_files_pending = false; wifi_tx_frame(0x03); return; }

  // Pack Tenlog-compatible status payload (bytes 0..35)
  memset(wifi_status, 0, 48);
  const int16_t x10 = (int16_t)(ExtUI::getAxisPosition_mm(ExtUI::X) * 10.0f) + 1000;
  const int16_t y10 = (int16_t)(ExtUI::getAxisPosition_mm(ExtUI::Y) * 10.0f);
  const int16_t z10 = (int16_t)(ExtUI::getAxisPosition_mm(ExtUI::Z) * 10.0f);
  const uint16_t t0t = (uint16_t)(ExtUI::getTargetTemp_celsius(ExtUI::H0) * 100.0f);
  const uint16_t t0c = (uint16_t)(ExtUI::getActualTemp_celsius(ExtUI::H0) * 100.0f);
  const uint16_t t1t = (uint16_t)(ExtUI::getTargetTemp_celsius(ExtUI::H1) * 100.0f);
  const uint16_t t1c = (uint16_t)(ExtUI::getActualTemp_celsius(ExtUI::H1) * 100.0f);
  const uint16_t bdt = (uint16_t)(ExtUI::getTargetTemp_celsius(ExtUI::BED) * 100.0f);
  const uint16_t bdc = (uint16_t)(ExtUI::getActualTemp_celsius(ExtUI::BED) * 100.0f);
  const uint16_t fr  = (uint16_t)ExtUI::getFeedrate_percent();
  const uint8_t  pst = ExtUI::isPrintingFromMediaPaused() ? 2 : (ExtUI::isPrintingFromMedia() ? 1 : 0);
  const uint32_t sec = ExtUI::getProgress_seconds_elapsed();
  const uint16_t mins = (uint16_t)(sec / 60);

  wifi_status[0]  = x10 >> 8; wifi_status[1]  = x10 & 0xFF;
  wifi_status[2]  = y10 >> 8; wifi_status[3]  = y10 & 0xFF;
  wifi_status[4]  = z10 >> 8; wifi_status[5]  = z10 & 0xFF;
  wifi_status[6]  = t0t >> 8; wifi_status[7]  = t0t & 0xFF;
  wifi_status[8]  = t0c >> 8; wifi_status[9]  = t0c & 0xFF;
  wifi_status[10] = t1t >> 8; wifi_status[11] = t1t & 0xFF;
  wifi_status[12] = t1c >> 8; wifi_status[13] = t1c & 0xFF;
  wifi_status[14] = bdt >> 8; wifi_status[15] = bdt & 0xFF;
  wifi_status[16] = bdc >> 8; wifi_status[17] = bdc & 0xFF;
  wifi_status[18] = (uint8_t)ExtUI::getTargetFan_percent(ExtUI::FAN0);
  wifi_status[19] = fr & 0xFF;
  wifi_status[20] = pst;
  wifi_status[21] = (uint8_t)ExtUI::getProgress_percent();
  wifi_status[22] = (uint8_t)ExtUI::getActiveTool();
  wifi_status[23] = 1; // IDEX mode
  wifi_status[24] = mins >> 8; wifi_status[25] = mins & 0xFF;
  wifi_status[26] = pst > 0 ? 1 : 0;
  wifi_status[27] = t0t > 0 ? 1 : 0;
  wifi_status[28] = t1t > 0 ? 1 : 0;
  wifi_status[29] = bdt > 0 ? 1 : 0;
  wifi_status[33] = fr >> 8;
  wifi_status[34] = card.isMounted() ? 1 : 0;
  wifi_status[35] = (uint8_t)(sec % 60);
  // Extra fields (bytes 36..43): E0 & E1 independent steps/mm * 100 for Mainsail Web UI!
  const uint32_t e0s = (uint32_t)(ExtUI::getAxisSteps_per_mm(ExtUI::E0) * 100.0f + 0.5f);
  const uint32_t e1s = (uint32_t)(ExtUI::getAxisSteps_per_mm(ExtUI::E1) * 100.0f + 0.5f);
  wifi_status[36] = (e0s >> 16) & 0xFF; wifi_status[37] = (e0s >> 8) & 0xFF; wifi_status[38] = e0s & 0xFF;
  wifi_status[39] = (e1s >> 16) & 0xFF; wifi_status[40] = (e1s >> 8) & 0xFF; wifi_status[41] = e1s & 0xFF;

  wifi_tx_frame(0x07);
}

#endif // EXTENSIBLE_UI
