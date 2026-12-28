/**
 * KaliOS x Tenlog TJC4827X243_011R Extensible UI Driver for Marlin 2.1.3 (HC32F460)
 * V7: Direct M4_USART1 DDL driver (TX permanent-enable, zero TCIE/TE race, RXNE-gated RX ISR),
 *     separate binary/ASCII RX framing, paced telemetry + vHb heartbeat, exact opcode matching,
 *     removed missing widget writes, and M990 Q quiet readback diagnostic.
 */
#include "../../../inc/MarlinConfigPre.h"

#if ENABLED(EXTENSIBLE_UI)

#include "../ui_api.h"
#include "../../../MarlinCore.h"
#include "../../../module/planner.h"
#include "../../../module/motion.h"
#include "../../../module/temperature.h"
#include "../../../sd/cardreader.h"
#include "../../../gcode/queue.h"
#include <hc32_ddl.h>
#include <drivers/irqn/irqn.h>
#if ENABLED(FWRETRACT)
  #include "../../../feature/fwretract.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#ifndef TJC_BAUDRATE
  #define TJC_BAUDRATE 115200
#endif

// ============================================================================
// Direct M4_USART1 DDL driver (PC4 = TX, PC5 = RX) — bypasses Usart.cpp
// ============================================================================
#define TJC_RX_RING_SZ 256
static volatile uint8_t  tjc_rx_ring[TJC_RX_RING_SZ];
static volatile uint16_t tjc_rx_head = 0;
static volatile uint16_t tjc_rx_tail = 0;

static IRQn_Type tjc_ri_irqn;
static IRQn_Type tjc_ei_irqn;
static bool      tjc_uart_inited = false;
static uint8_t   tjc_baud_ok = 0;

// Diagnostic counters (read via M990)
static volatile uint32_t tjc_rx_irq_cnt = 0;
static volatile uint32_t tjc_rx_irq_empty = 0;
static volatile uint32_t tjc_fe = 0;
static volatile uint32_t tjc_pe = 0;
static volatile uint32_t tjc_ore = 0;

static uint32_t tjc_tx_cmds = 0;
static uint32_t tjc_rx_bytes = 0;
static uint8_t  tjc_rx_last[16];
static uint8_t  tjc_rx_last_len = 0;

static bool     tjc_quiet = false;

// Framing parser state
static char     rx_buf[128];
static uint8_t  rx_len = 0;
static bool     in_bin_frame = false;
static uint8_t  ff_count = 0;
static bool     rx_overflow = false;

static millis_t last_status_ms = 0;
static bool     settings_pushed = false;
static uint16_t file_page = 0;
static float    babystep_total = 0.0f;

// Non-blocking onboard active buzzer (PE3, HIGH=ON)
static bool     beep_active = false;
static millis_t beep_off_ms = 0;

static inline void tjc_beep_stop() {
  WRITE(PE3, LOW);
  beep_active = false;
}

static inline void tjc_click_beep(const uint16_t ms = 18) {
  WRITE(PE3, HIGH);
  beep_active = true;
  beep_off_ms = millis() + ms;
}

// Zero-bloat fixed-point formatter (avoids newlib-nano disabled %f in snprintf)
static void fmt_fixed(char *dst, const size_t sz, const float v, const uint8_t dec, const bool show_plus = false) {
  const int32_t scale = (dec == 1) ? 10 : 100;
  const int32_t scaled = (int32_t)lroundf(v * (float)scale);
  const bool neg = (scaled < 0);
  const uint32_t mag = neg ? (uint32_t)(-scaled) : (uint32_t)scaled;
  const uint32_t ip = mag / (uint32_t)scale;
  const uint32_t fp = mag % (uint32_t)scale;
  const char *sign = neg ? "-" : (show_plus ? "+" : "");
  if (dec == 1) snprintf(dst, sz, "%s%lu.%lu", sign, (unsigned long)ip, (unsigned long)fp);
  else          snprintf(dst, sz, "%s%lu.%02lu", sign, (unsigned long)ip, (unsigned long)fp);
}

extern void tl_esp32_init();
extern void tl_esp32_idle();
extern const char* tl_esp32_get_ip();
extern void tl_esp32_send_wifi_cfg(const char *payload);

bool tjc_is_quiet() { return tjc_quiet; }

static void tjc_rx_isr(void) {
  if (USART_GetStatus(M4_USART1, UsartRxNoEmpty) != Set) {
    tjc_rx_irq_empty++;
    return;
  }
  const uint8_t b = (uint8_t)USART_RecData(M4_USART1);
  tjc_rx_irq_cnt++;
  const uint16_t next = (uint16_t)((tjc_rx_head + 1u) % TJC_RX_RING_SZ);
  if (next != tjc_rx_tail) {
    tjc_rx_ring[tjc_rx_head] = b;
    tjc_rx_head = next;
  } else {
    tjc_ore++;
  }
}

static void tjc_err_isr(void) {
  if (USART_GetStatus(M4_USART1, UsartFrameErr) == Set) {
    USART_ClearStatus(M4_USART1, UsartFrameErr);
    tjc_fe++;
  }
  if (USART_GetStatus(M4_USART1, UsartParityErr) == Set) {
    USART_ClearStatus(M4_USART1, UsartParityErr);
    tjc_pe++;
  }
  if (USART_GetStatus(M4_USART1, UsartOverrunErr) == Set) {
    USART_ClearStatus(M4_USART1, UsartOverrunErr);
    tjc_ore++;
  }
}

static void tjc_uart_init(const uint32_t baud) {
  if (tjc_uart_inited) {
    USART_FuncCmd(M4_USART1, UsartRxInt, Disable);
    USART_FuncCmd(M4_USART1, UsartRx, Disable);
    USART_FuncCmd(M4_USART1, UsartTx, Disable);

    NVIC_DisableIRQ(tjc_ri_irqn);
    NVIC_ClearPendingIRQ(tjc_ri_irqn);
    enIrqResign(tjc_ri_irqn);
    irqn_aa_resign(tjc_ri_irqn, "tjc_u1_ri");

    NVIC_DisableIRQ(tjc_ei_irqn);
    NVIC_ClearPendingIRQ(tjc_ei_irqn);
    enIrqResign(tjc_ei_irqn);
    irqn_aa_resign(tjc_ei_irqn, "tjc_u1_ei");
    tjc_uart_inited = false;
  }

  tjc_rx_head = 0;
  tjc_rx_tail = 0;
  in_bin_frame = false;
  ff_count = 0;
  rx_len = 0;
  rx_overflow = false;

  PWC_Fcg1PeriphClockCmd(PWC_FCG1_PERIPH_USART1, Enable);
  PORT_SetFunc(PortC, Pin04, Func_Usart1_Tx, Disable);
  PORT_SetFunc(PortC, Pin05, Func_Usart1_Rx, Disable);

  USART_DeInit(M4_USART1);

  stc_usart_uart_init_t cfg;
  MEM_ZERO_STRUCT(cfg);
  cfg.enClkMode    = UsartIntClkCkNoOutput;
  cfg.enClkDiv     = (baud <= 19200u) ? UsartClkDiv_16 : UsartClkDiv_4;
  cfg.enDataLength = UsartDataBits8;
  cfg.enDirection  = UsartDataLsbFirst;
  cfg.enStopBit    = UsartOneStopBit;
  cfg.enParity     = UsartParityNone;
  cfg.enSampleMode = UsartSampleBit8;
  cfg.enDetectMode = UsartStartBitFallEdge;
  cfg.enHwFlow     = UsartRtsEnable;

  USART_UART_Init(M4_USART1, &cfg);
  tjc_baud_ok = (USART_SetBaudrate(M4_USART1, baud) == Ok) ? 1 : 0;
  USART_FuncCmd(M4_USART1, UsartNoiseFilter, Disable);

  stc_irq_regi_conf_t irc;
  irqn_aa_get(tjc_ri_irqn, "tjc_u1_ri");
  irc.enIntSrc    = INT_USART1_RI;
  irc.enIRQn      = tjc_ri_irqn;
  irc.pfnCallback = tjc_rx_isr;
  enIrqRegistration(&irc);
  NVIC_SetPriority(tjc_ri_irqn, DDL_IRQ_PRIORITY_03);
  NVIC_ClearPendingIRQ(tjc_ri_irqn);
  NVIC_EnableIRQ(tjc_ri_irqn);

  irqn_aa_get(tjc_ei_irqn, "tjc_u1_ei");
  irc.enIntSrc    = INT_USART1_EI;
  irc.enIRQn      = tjc_ei_irqn;
  irc.pfnCallback = tjc_err_isr;
  enIrqRegistration(&irc);
  NVIC_SetPriority(tjc_ei_irqn, DDL_IRQ_PRIORITY_03);
  NVIC_ClearPendingIRQ(tjc_ei_irqn);
  NVIC_EnableIRQ(tjc_ei_irqn);

  // Permanent TX + RX + RXNE interrupt (no TX interrupts -> zero TCIE/TE race)
  USART_FuncCmd(M4_USART1, UsartRx, Enable);
  USART_FuncCmd(M4_USART1, UsartRxInt, Enable);
  USART_FuncCmd(M4_USART1, UsartTx, Enable);
  tjc_uart_inited = true;
}

static inline void tjc_uart_putc(const uint8_t c) {
  uint32_t guard = 60000u;
  while (USART_GetStatus(M4_USART1, UsartTxEmpty) != Set && --guard) {}
  USART_SendData(M4_USART1, c);
}

static inline void tjc_uart_wait_tc() {
  uint32_t guard = 60000u;
  while (USART_GetStatus(M4_USART1, UsartTxComplete) != Set && --guard) {}
}

static inline bool tjc_uart_avail() {
  return tjc_rx_head != tjc_rx_tail;
}

static inline int tjc_uart_read() {
  if (tjc_rx_head == tjc_rx_tail) return -1;
  const uint8_t b = tjc_rx_ring[tjc_rx_tail];
  tjc_rx_tail = (uint16_t)((tjc_rx_tail + 1u) % TJC_RX_RING_SZ);
  return b;
}

static void tjc_send_end() {
  tjc_uart_putc(0xFF);
  tjc_uart_putc(0xFF);
  tjc_uart_putc(0xFF);
  tjc_uart_wait_tc();
}

static void tjc_send_empty() {
  tjc_uart_putc(0x00);
  tjc_send_end();
}

static void tjc_send_raw(const char *s) {
  while (*s) tjc_uart_putc((uint8_t)*s++);
  tjc_send_end();
}

void tjc_send(const char *s) {
  tjc_send_raw(s);
  tjc_tx_cmds++;
  delay(6);
}

static size_t tjc_capture(uint8_t *buf, const size_t cap, const uint32_t ms) {
  const millis_t t0 = millis();
  size_t n = 0;
  while ((millis() - t0) < ms && n < cap) {
    while (tjc_uart_avail() && n < cap) {
      buf[n++] = (uint8_t)tjc_uart_read();
    }
    delay(1);
  }
  return n;
}

static size_t fmt_hex(char *out, const size_t out_sz, const size_t pos_in, const char *label, const uint8_t *buf, const size_t n, const size_t max_show) {
  size_t pos = pos_in;
  if (pos + 16 >= out_sz) return pos;
  pos += (size_t)snprintf(out + pos, out_sz - pos, "%s=%u[", label, (unsigned)n);
  for (size_t i = 0; i < n && i < max_show && pos + 4 < out_sz; i++) {
    pos += (size_t)snprintf(out + pos, out_sz - pos, "%02X", buf[i]);
  }
  if (pos + 2 < out_sz) out[pos++] = ']';
  out[pos] = '\0';
  return pos;
}

static size_t fmt_ascii(char *out, const size_t out_sz, const size_t pos_in, const uint32_t baud, const uint8_t *buf, const size_t n, const size_t max_show) {
  size_t pos = pos_in;
  if (pos + 24 >= out_sz) return pos;
  pos += (size_t)snprintf(out + pos, out_sz - pos, " %lu:n=%u[", (unsigned long)baud, (unsigned)n);
  for (size_t i = 0; i < n && i < max_show && pos + 4 < out_sz; i++) {
    const uint8_t c = buf[i];
    if (c >= 32 && c < 127) out[pos++] = (char)c;
    else pos += (size_t)snprintf(out + pos, out_sz - pos, "\\%02X", c);
  }
  if (pos + 2 < out_sz) out[pos++] = ']';
  out[pos] = '\0';
  return pos;
}

static void tjc_record_rx(const uint8_t raw) {
  tjc_rx_bytes++;
  if (tjc_rx_last_len < sizeof(tjc_rx_last)) {
    tjc_rx_last[tjc_rx_last_len++] = raw;
  } else {
    memmove(tjc_rx_last, tjc_rx_last + 1, sizeof(tjc_rx_last) - 1);
    tjc_rx_last[sizeof(tjc_rx_last) - 1] = raw;
  }
}

void tjc_diag_run(const char *arg, char *out, size_t out_sz) {
  while (arg && *arg == ' ') arg++;
  const char mode = (arg && *arg) ? arg[0] : 0;

  if (mode == 'S' || mode == 's') {
    tjc_quiet = true;
    snprintf(out, out_sz, "TJC QUIET ON");
    return;
  }
  if (mode == 'R' || mode == 'r') {
    tjc_quiet = false;
    snprintf(out, out_sz, "TJC QUIET OFF");
    return;
  }

  if (mode == 'Q' || mode == 'q') {
    // Codex quiet readback: pause TX, send stock empty frame + connect + sendme + bkcmd=3 write + get
    const bool prev_quiet = tjc_quiet;
    tjc_quiet = true;
    tjc_uart_wait_tc();
    while (tjc_uart_avail()) (void)tjc_uart_read();
    delay(80);
    while (tjc_uart_avail()) (void)tjc_uart_read();

    uint8_t bc[48], bs[16], bw[16], bg[24];
    tjc_send_empty();
    delay(20);
    tjc_send_raw("connect");
    const size_t nc = tjc_capture(bc, sizeof(bc), 300);

    tjc_send_raw("sendme");
    const size_t ns = tjc_capture(bs, sizeof(bs), 200);

    tjc_send_raw("bkcmd=3");
    delay(20);
    while (tjc_uart_avail()) (void)tjc_uart_read();
    tjc_send_raw("main.tE0.txt=\"88/0\"");
    const size_t nw = tjc_capture(bw, sizeof(bw), 200);

    tjc_send_raw("get main.tE0.txt");
    const size_t ng = tjc_capture(bg, sizeof(bg), 250);

    tjc_send_raw("bkcmd=0");
    delay(20);
    while (tjc_uart_avail()) (void)tjc_uart_read();

    in_bin_frame = false;
    ff_count = 0;
    rx_len = 0;
    rx_overflow = false;
    tjc_quiet = prev_quiet;

    size_t pos = (size_t)snprintf(out, out_sz, "Q ");
    pos = fmt_hex(out, out_sz, pos, "C", bc, nc, 14);
    if (pos + 2 < out_sz) out[pos++] = ' ';
    pos = fmt_hex(out, out_sz, pos, "S", bs, ns, 8);
    if (pos + 2 < out_sz) out[pos++] = ' ';
    pos = fmt_hex(out, out_sz, pos, "W", bw, nw, 8);
    if (pos + 2 < out_sz) out[pos++] = ' ';
    pos = fmt_hex(out, out_sz, pos, "G", bg, ng, 12);
    snprintf(out + pos, out_sz - pos, " E=%lu/%lu/%lu",
             (unsigned long)tjc_fe, (unsigned long)tjc_pe, (unsigned long)tjc_ore);
    return;
  }

  if (mode == 'P' || mode == 'p') {
    const bool prev_quiet = tjc_quiet;
    tjc_quiet = true;
    static const uint32_t bauds[] = { 115200u, 9600u, 38400u };
    size_t pos = (size_t)snprintf(out, out_sz, "PROBE");
    for (uint8_t bi = 0; bi < 3; bi++) {
      tjc_uart_init(bauds[bi]);
      delay(20);
      tjc_send_empty();
      delay(20);
      tjc_send_raw("connect");
      uint8_t buf[32];
      const size_t n = tjc_capture(buf, sizeof(buf), 250);
      pos = fmt_ascii(out, out_sz, pos, bauds[bi], buf, n, 12);
    }
    tjc_uart_init(TJC_BAUDRATE);
    tjc_quiet = prev_quiet;
    return;
  }

  // Default: hardware register, IRQ, error, and counter snapshot
  stc_clk_freq_t cf;
  CLK_GetClockFreq(&cf);
  const uint32_t cr1  = M4_USART1->CR1;
  const uint32_t brr  = M4_USART1->BRR;
  const uint32_t pr   = M4_USART1->PR;
  const uint32_t sr   = M4_USART1->SR;
  const uint16_t pfs4 = M4_PORT->PFSRC4;
  const uint16_t pfs5 = M4_PORT->PFSRC5;
  const uint16_t pidr = M4_PORT->PIDRC;
  size_t pos = (size_t)snprintf(
    out, out_sz,
    "SYS=%lu P1=%lu CR1=%lX BRR=%lX PR=%lX SR=%lX PF4=%X PF5=%X PC4=%u PC5=%u BOK=%u TX=%lu RX=%lu IRQ=%lu EMP=%lu ERR=%lu/%lu/%lu LAST=",
    (unsigned long)cf.sysclkFreq,
    (unsigned long)cf.pclk1Freq,
    (unsigned long)cr1,
    (unsigned long)brr,
    (unsigned long)pr,
    (unsigned long)sr,
    (unsigned)pfs4,
    (unsigned)pfs5,
    (unsigned)((pidr >> 4) & 1),
    (unsigned)((pidr >> 5) & 1),
    (unsigned)tjc_baud_ok,
    (unsigned long)tjc_tx_cmds,
    (unsigned long)tjc_rx_bytes,
    (unsigned long)tjc_rx_irq_cnt,
    (unsigned long)tjc_rx_irq_empty,
    (unsigned long)tjc_fe,
    (unsigned long)tjc_pe,
    (unsigned long)tjc_ore
  );
  for (uint8_t i = 0; i < tjc_rx_last_len && pos + 3 < out_sz; i++) {
    pos += (size_t)snprintf(out + pos, out_sz - pos, "%02X", tjc_rx_last[i]);
  }
  out[pos] = '\0';
}

static millis_t settings_dirty_ms = 0;

void tjc_mark_settings_dirty() {
  settings_dirty_ms = millis() + 350;
}

static void tjc_push_settings() {
  char cmd[96];
  tjc_send("sleep=0");
  tjc_send("bkcmd=0");
  snprintf(cmd, sizeof(cmd), "settings.xEs.val=%ld",  (long)lroundf(ExtUI::getAxisSteps_per_mm(ExtUI::E0) * 100.0f)); tjc_send(cmd);
  snprintf(cmd, sizeof(cmd), "settings.xE1s.val=%ld", (long)lroundf(ExtUI::getAxisSteps_per_mm(ExtUI::E1) * 100.0f)); tjc_send(cmd);
  #if ENABLED(DUAL_X_CARRIAGE)
    char b0[16], b1[16], b2[16];
    fmt_fixed(b0, sizeof(b0), ExtUI::getNozzleOffset_mm(ExtUI::X, ExtUI::E1), 2);
    fmt_fixed(b1, sizeof(b1), ExtUI::getNozzleOffset_mm(ExtUI::Y, ExtUI::E1), 2);
    fmt_fixed(b2, sizeof(b2), ExtUI::getNozzleOffset_mm(ExtUI::Z, ExtUI::E1), 2);
    snprintf(cmd, sizeof(cmd), "calib.tX2.txt=\"%s\"", b0); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "calib.tY2.txt=\"%s\"", b1); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "calib.tZ2.txt=\"%s\"", b2); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "settings.tX2.txt=\"%s\"", b0); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "settings.tY2.txt=\"%s\"", b1); tjc_send(cmd);
  #endif
  {
    char bb[16];
    fmt_fixed(bb, sizeof(bb), babystep_total, 2, true);
    snprintf(cmd, sizeof(cmd), "calib.tBaby.txt=\"%s\"", bb); tjc_send(cmd);
  }
  #if ENABLED(FWRETRACT)
    snprintf(cmd, sizeof(cmd), "retract.xRetLen.val=%ld", (long)lroundf(fwretract.settings.retract_length * 100.0f)); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "retract.nRetSpd.val=%ld", (long)lroundf(fwretract.settings.retract_feedrate_mm_s)); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "retract.xRetZ.val=%ld",   (long)lroundf(fwretract.settings.retract_zraise * 100.0f)); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "retract.xRecAdd.val=%ld", (long)lroundf(fwretract.settings.retract_recover_extra * 100.0f)); tjc_send(cmd);
    snprintf(cmd, sizeof(cmd), "retract.nRecSpd.val=%ld", (long)lroundf(fwretract.settings.retract_recover_feedrate_mm_s)); tjc_send(cmd);
    #if ENABLED(FWRETRACT_AUTORETRACT)
      const bool auto_on = fwretract.autoretract_enabled;
      snprintf(cmd, sizeof(cmd), "retract.tAuto.txt=\"%s\"", auto_on ? "ON" : "OFF"); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "retract.vAuto.val=%d", auto_on ? 1 : 0); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "retract.mAOn.picc=%d", auto_on ? 19 : 8); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "retract.mAOff.picc=%d", auto_on ? 8 : 19); tjc_send(cmd);
    #endif
  #endif
  const uint8_t cur_t = (ExtUI::getActiveTool() == ExtUI::E1) ? 1 : 0;
  snprintf(cmd, sizeof(cmd), "move.vTool.val=%d", cur_t); tjc_send(cmd);
  snprintf(cmd, sizeof(cmd), "move.mT0.picc=%d", cur_t == 0 ? 15 : 4); tjc_send(cmd);
  snprintf(cmd, sizeof(cmd), "move.mT1.picc=%d", cur_t == 1 ? 15 : 4); tjc_send(cmd);
  snprintf(cmd, sizeof(cmd), "retract.mRT0.picc=%d", cur_t == 0 ? 19 : 8); tjc_send(cmd);
  snprintf(cmd, sizeof(cmd), "retract.mRT1.picc=%d", cur_t == 1 ? 19 : 8); tjc_send(cmd);
}

static void tjc_push_files(uint16_t page) {
  char cmd[96];
  #if ENABLED(SDSUPPORT)
    if (!card.isMounted()) card.mount();
    if (!card.isMounted()) {
      for (uint8_t i = 0; i < 5; i++) {
        snprintf(cmd, sizeof(cmd), "files.tF%u.txt=\"%s\"", i, i == 0 ? "(No TF Card)" : "");
        tjc_send(cmd);
      }
      tjc_send("files.tPage.txt=\"0/0\"");
      return;
    }
    const uint16_t total = card.get_num_items();
    const uint16_t pages = (total == 0) ? 1 : (uint16_t)((total + 4u) / 5u);
    if (page >= pages) page = (uint16_t)(pages - 1u);
    file_page = page;
    for (uint8_t i = 0; i < 5; i++) {
      const uint16_t idx = (uint16_t)(page * 5u + i);
      if (idx < total) {
        card.selectFileByIndex(idx);
        const char *name = card.longest_filename();
        if (!name || !name[0]) name = card.filename;
        snprintf(cmd, sizeof(cmd), "files.tF%u.txt=\"%.26s\"", i, name);
      } else {
        snprintf(cmd, sizeof(cmd), "files.tF%u.txt=\"\"", i);
      }
      tjc_send(cmd);
    }
    snprintf(cmd, sizeof(cmd), "files.tPage.txt=\"%u/%u\"", (unsigned)(page + 1u), (unsigned)pages);
    tjc_send(cmd);
  #endif
}

static uint8_t push_group = 0;
static uint8_t last_pushed_tool = 0xFF;

static void tjc_push_status() {
  char cmd[96];
  const uint8_t cur_tool = (ExtUI::getActiveTool() == ExtUI::E1) ? 1 : 0;
  if (cur_tool != last_pushed_tool) {
    last_pushed_tool = cur_tool;
    snprintf(cmd, sizeof(cmd), "move.vTool.val=%u", (unsigned)cur_tool);
    tjc_send(cmd);
  }
  const float x  = ExtUI::getAxisPosition_mm(ExtUI::X);
  const float y  = ExtUI::getAxisPosition_mm(ExtUI::Y);
  const float z  = ExtUI::getAxisPosition_mm(ExtUI::Z);
  const int16_t t0c = (int16_t)lroundf(ExtUI::getActualTemp_celsius(ExtUI::H0));
  const int16_t t0t = (int16_t)lroundf(ExtUI::getTargetTemp_celsius(ExtUI::H0));
  const int16_t t1c = (int16_t)lroundf(ExtUI::getActualTemp_celsius(ExtUI::H1));
  const int16_t t1t = (int16_t)lroundf(ExtUI::getTargetTemp_celsius(ExtUI::H1));
  const int16_t bdc = (int16_t)lroundf(ExtUI::getActualTemp_celsius(ExtUI::BED));
  const int16_t bdt = (int16_t)lroundf(ExtUI::getTargetTemp_celsius(ExtUI::BED));
  const int16_t fan = (int16_t)ExtUI::getTargetFan_percent(ExtUI::FAN0);
  const int8_t  prg = (int8_t)ExtUI::getProgress_percent();
  const uint32_t mins = ExtUI::getProgress_seconds_elapsed() / 60;
  const char *ip = tl_esp32_get_ip();

  switch (push_group) {
    case 0:
      tjc_send("main.vHb.val=0");
      snprintf(cmd, sizeof(cmd), "main.tE0.txt=\"%d/%d\"", t0c, t0t); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "main.tE1.txt=\"%d/%d\"", t1c, t1t); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "main.tBed.txt=\"%d/%d\"", bdc, bdt); tjc_send(cmd);
      break;
    case 1: {
      char s0[16], s1[16], s2[16], s3[16], s4[16];
      fmt_fixed(s0, sizeof(s0), x, 1);
      fmt_fixed(s1, sizeof(s1), y, 1);
      fmt_fixed(s2, sizeof(s2), z, 2);
      fmt_fixed(s3, sizeof(s3), ExtUI::getAxisSteps_per_mm(ExtUI::E0), 1);
      fmt_fixed(s4, sizeof(s4), ExtUI::getAxisSteps_per_mm(ExtUI::E1), 1);
      snprintf(cmd, sizeof(cmd), "main.tX.txt=\"%s\"", s0); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "main.tY.txt=\"%s\"", s1); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "main.tZ.txt=\"%s\"", s2); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "main.tE0s.txt=\"%s\"", s3); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "main.tE1s.txt=\"%s\"", s4); tjc_send(cmd);
      break;
    }
    case 2:
      snprintf(cmd, sizeof(cmd), "temp.tE0.txt=\"%d/%d\"", t0c, t0t); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "temp.tE1.txt=\"%d/%d\"", t1c, t1t); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "temp.tBed.txt=\"%d/%d\"", bdc, bdt); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "temp.tFan.txt=\"%d%%\"", fan); tjc_send(cmd);
      break;
    case 3:
      snprintf(cmd, sizeof(cmd), "printing.tProg.txt=\"%d%%\"", (int)prg); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "printing.jProg.val=%d", (int)prg); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "printing.tTime.txt=\"%02lu:%02lu\"", (unsigned long)(mins / 60), (unsigned long)(mins % 60)); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "printing.tE0.txt=\"%d/%d\"", t0c, t0t); tjc_send(cmd);
      break;
    case 4:
      snprintf(cmd, sizeof(cmd), "printing.tE1.txt=\"%d/%d\"", t1c, t1t); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "printing.tBed.txt=\"%d/%d\"", bdc, bdt); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "settings.tIP.txt=\"%s\"", ip); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "wifi.tIP.txt=\"%s\"", ip); tjc_send(cmd);
      break;
    case 5: {
      snprintf(cmd, sizeof(cmd), "settings.xEs.val=%ld",  (long)lroundf(ExtUI::getAxisSteps_per_mm(ExtUI::E0) * 100.0f)); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "settings.xE1s.val=%ld", (long)lroundf(ExtUI::getAxisSteps_per_mm(ExtUI::E1) * 100.0f)); tjc_send(cmd);
      #if ENABLED(DUAL_X_CARRIAGE)
        char b0[16], b1[16], b2[16];
        fmt_fixed(b0, sizeof(b0), ExtUI::getNozzleOffset_mm(ExtUI::X, ExtUI::E1), 2);
        fmt_fixed(b1, sizeof(b1), ExtUI::getNozzleOffset_mm(ExtUI::Y, ExtUI::E1), 2);
        fmt_fixed(b2, sizeof(b2), ExtUI::getNozzleOffset_mm(ExtUI::Z, ExtUI::E1), 2);
        snprintf(cmd, sizeof(cmd), "calib.tX2.txt=\"%s\"", b0); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "calib.tY2.txt=\"%s\"", b1); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "calib.tZ2.txt=\"%s\"", b2); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "settings.tX2.txt=\"%s\"", b0); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "settings.tY2.txt=\"%s\"", b1); tjc_send(cmd);
      #endif
      char bb[16];
      fmt_fixed(bb, sizeof(bb), babystep_total, 2, true);
      snprintf(cmd, sizeof(cmd), "calib.tBaby.txt=\"%s\"", bb); tjc_send(cmd);
      break;
    }
    case 6:
      #if ENABLED(FWRETRACT)
        snprintf(cmd, sizeof(cmd), "retract.xRetLen.val=%ld", (long)lroundf(fwretract.settings.retract_length * 100.0f)); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "retract.nRetSpd.val=%ld", (long)lroundf(fwretract.settings.retract_feedrate_mm_s)); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "retract.xRetZ.val=%ld",   (long)lroundf(fwretract.settings.retract_zraise * 100.0f)); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "retract.xRecAdd.val=%ld", (long)lroundf(fwretract.settings.retract_recover_extra * 100.0f)); tjc_send(cmd);
        snprintf(cmd, sizeof(cmd), "retract.nRecSpd.val=%ld", (long)lroundf(fwretract.settings.retract_recover_feedrate_mm_s)); tjc_send(cmd);
        #if ENABLED(FWRETRACT_AUTORETRACT)
          snprintf(cmd, sizeof(cmd), "retract.tAuto.txt=\"%s\"", fwretract.autoretract_enabled ? "ON" : "OFF"); tjc_send(cmd);
          snprintf(cmd, sizeof(cmd), "retract.vAuto.val=%d", fwretract.autoretract_enabled ? 1 : 0); tjc_send(cmd);
          snprintf(cmd, sizeof(cmd), "retract.mAOn.picc=%d", fwretract.autoretract_enabled ? 19 : 8); tjc_send(cmd);
          snprintf(cmd, sizeof(cmd), "retract.mAOff.picc=%d", fwretract.autoretract_enabled ? 8 : 19); tjc_send(cmd);
        #endif
      #endif
      snprintf(cmd, sizeof(cmd), "move.mT0.picc=%d", cur_tool == 0 ? 15 : 4); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "move.mT1.picc=%d", cur_tool == 1 ? 15 : 4); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "retract.mRT0.picc=%d", cur_tool == 0 ? 19 : 8); tjc_send(cmd);
      snprintf(cmd, sizeof(cmd), "retract.mRT1.picc=%d", cur_tool == 1 ? 19 : 8); tjc_send(cmd);
      break;
  }
  push_group = (push_group + 1) % 7;
}

static bool is_cmd(const char *line, const char *op) {
  const size_t n = strlen(op);
  return strncmp(line, op, n) == 0 && (line[n] == '\0' || line[n] == ' ');
}

static bool parse_param(const char *line, char key, float &out) {
  const char *p = line;
  while (*p) {
    if (*p == key && (p == line || *(p - 1) == ' ')) {
      out = (float)atof(p + 1);
      return true;
    }
    p++;
  }
  return false;
}

void handle_tjc_line(char *line) {
  while (*line == ' ' || *line == '\r' || *line == '\n') line++;
  size_t lln = strlen(line);
  while (lln > 0 && (line[lln - 1] == ' ' || line[lln - 1] == '\r' || line[lln - 1] == '\n')) line[--lln] = '\0';
  if (!*line) return;

  // Touchscreen T0/T1 switches active extruder & coordinate frame only (no carriage movement)
  if (strcmp(line, "T0") == 0) { ExtUI::injectCommands(F("T0 S1")); return; }
  if (strcmp(line, "T1") == 0) { ExtUI::injectCommands(F("T1 S1")); return; }

  if (is_cmd(line, "TL_TEMP")) {
    int ch = 0, delta = 0;
    if (sscanf(line + 8, "%d %d", &ch, &delta) == 2) {
      if (ch == 0) {
        int nt = (int)ExtUI::getTargetTemp_celsius(ExtUI::H0) + delta;
        ExtUI::setTargetTemp_celsius(constrain(nt, 0, 300), ExtUI::H0);
      } else if (ch == 1) {
        int nt = (int)ExtUI::getTargetTemp_celsius(ExtUI::H1) + delta;
        ExtUI::setTargetTemp_celsius(constrain(nt, 0, 300), ExtUI::H1);
      } else if (ch == 2) {
        int nt = (int)ExtUI::getTargetTemp_celsius(ExtUI::BED) + delta;
        ExtUI::setTargetTemp_celsius(constrain(nt, 0, 140), ExtUI::BED);
      }
      push_group = 0; tjc_push_status();
      push_group = 2; tjc_push_status();
    }
    return;
  }

  if (is_cmd(line, "TL_SET_TEMP")) {
    char *endp = nullptr;
    const int ch = (int)strtol(line + 12, &endp, 10);
    if (endp && *endp) {
      const float val = (float)atof(endp);
      if (ch == 0)      ExtUI::setTargetTemp_celsius(constrain((int)lroundf(val), 0, 300), ExtUI::H0);
      else if (ch == 1) ExtUI::setTargetTemp_celsius(constrain((int)lroundf(val), 0, 300), ExtUI::H1);
      else if (ch == 2) ExtUI::setTargetTemp_celsius(constrain((int)lroundf(val), 0, 140), ExtUI::BED);
      push_group = 0; tjc_push_status();
      push_group = 2; tjc_push_status();
    }
    return;
  }

  if (is_cmd(line, "TL_FAN")) {
    int nf = constrain((int)ExtUI::getTargetFan_percent(ExtUI::FAN0) + atoi(line + 7), 0, 100);
    ExtUI::setTargetFan_percent(nf, ExtUI::FAN0);
    push_group = 2; tjc_push_status();
    return;
  }

  if (is_cmd(line, "TL_SET_FAN")) {
    int pct = constrain(atoi(line + 11), 0, 100);
    ExtUI::setTargetFan_percent(pct, ExtUI::FAN0);
    push_group = 2; tjc_push_status();
    return;
  }

  if (is_cmd(line, "TL_STEP")) {
    char *endp = nullptr;
    const int ch = (int)strtol(line + 8, &endp, 10);
    if (endp && *endp) {
      const float delta = (float)atof(endp);
      auto ax = (ch == 1) ? ExtUI::E1 : ExtUI::E0;
      ExtUI::setAxisSteps_per_mm(constrain(ExtUI::getAxisSteps_per_mm(ax) + delta, 50.0f, 1000.0f), ax);
      tjc_push_settings();
      push_group = 1; tjc_push_status();
    }
    return;
  }

  if (is_cmd(line, "TL_OFF")) {
    char axc = line[7]; float delta = (float)atof(line + 9);
    #if ENABLED(DUAL_X_CARRIAGE)
      if (axc == 'X') ExtUI::setNozzleOffset_mm(ExtUI::getNozzleOffset_mm(ExtUI::X, ExtUI::E1) + delta, ExtUI::X, ExtUI::E1);
      else if (axc == 'Y') ExtUI::setNozzleOffset_mm(ExtUI::getNozzleOffset_mm(ExtUI::Y, ExtUI::E1) + delta, ExtUI::Y, ExtUI::E1);
      else if (axc == 'Z') ExtUI::setNozzleOffset_mm(ExtUI::getNozzleOffset_mm(ExtUI::Z, ExtUI::E1) + delta, ExtUI::Z, ExtUI::E1);
      tjc_push_settings();
    #endif
    return;
  }

  if (is_cmd(line, "TL_RET")) {
    #if ENABLED(FWRETRACT)
      char k = line[7]; float d = (float)atof(line + 9);
      if (k == 'L') fwretract.settings.retract_length = constrain(fwretract.settings.retract_length + d, 0.0f, 10.0f);
      else if (k == 'F') fwretract.settings.retract_feedrate_mm_s = constrain(fwretract.settings.retract_feedrate_mm_s + d, 5.0f, 120.0f);
      else if (k == 'Z') fwretract.settings.retract_zraise = constrain(fwretract.settings.retract_zraise + d, 0.0f, 5.0f);
      else if (k == 'E') fwretract.settings.retract_recover_extra = constrain(fwretract.settings.retract_recover_extra + d, -2.0f, 5.0f);
      else if (k == 'R') fwretract.settings.retract_recover_feedrate_mm_s = constrain(fwretract.settings.retract_recover_feedrate_mm_s + d, 5.0f, 120.0f);
      else if (k == 'A') {
        #if ENABLED(FWRETRACT_AUTORETRACT)
          fwretract.autoretract_enabled = (d > 0.5f);
        #endif
      }
      tjc_push_settings();
    #endif
    return;
  }

  if (is_cmd(line, "TL_WIFI")) {
    tl_esp32_send_wifi_cfg(line + 8);
    tjc_send("wifi.tIP.txt=\"Reconnecting...\"");
    tjc_send("wifi.tMsg.txt=\"Connecting WiFi...\"");
    return;
  }

  if (is_cmd(line, "M19")) {
    if (strstr(line + 3, "N")) tjc_push_files((uint16_t)(file_page + 1u));
    else if (strstr(line + 3, "P")) tjc_push_files(file_page > 0 ? (uint16_t)(file_page - 1u) : 0);
    else { float p = 0; parse_param(line, 'S', p); tjc_push_files((uint16_t)(p < 0 ? 0 : p)); }
    return;
  }

  if (is_cmd(line, "M32")) {
    #if ENABLED(SDSUPPORT)
      float f = 0;
      if (parse_param(line, 'F', f)) {
        const uint16_t idx = (uint16_t)(file_page * 5u + (uint16_t)f);
        if (card.isMounted() && idx < card.get_num_items()) {
          card.selectFileByIndex(idx);
          if (!card.flag.filenameIsDir) {
            char cmd[64];
            const char *nm = card.longest_filename();
            snprintf(cmd, sizeof(cmd), "printing.tFile.txt=\"%.26s\"", (nm && nm[0]) ? nm : card.filename);
            tjc_send(cmd);
            card.openAndPrintFile(card.filename);
            tjc_send("page printing");
          }
        }
      }
    #endif
    return;
  }

  if (is_cmd(line, "M92")) {
    float r = 1.0f, t = -1.0f, v = 0.0f;
    parse_param(line, 'R', r); if (r <= 0.0f) r = 1.0f;
    bool hasT = parse_param(line, 'T', t);
    bool changed = false;
    if (parse_param(line, 'X', v)) { ExtUI::setAxisSteps_per_mm(v / r, ExtUI::X); changed = true; }
    if (parse_param(line, 'Y', v)) { ExtUI::setAxisSteps_per_mm(v / r, ExtUI::Y); changed = true; }
    if (parse_param(line, 'Z', v)) { ExtUI::setAxisSteps_per_mm(v / r, ExtUI::Z); changed = true; }
    if (parse_param(line, 'E', v)) {
      int tidx = hasT ? (int)t : 0;
      ExtUI::setAxisSteps_per_mm(v / r, tidx == 1 ? ExtUI::E1 : ExtUI::E0);
      changed = true;
    }
    if (changed) { tjc_push_settings(); push_group = 1; tjc_push_status(); ExtUI::injectCommands(F("M500")); }
    return;
  }

  if (is_cmd(line, "M290")) {
    float dz = 0;
    if (parse_param(line, 'Z', dz)) {
      babystep_total += dz;
      char bb[16], cmd[48];
      fmt_fixed(bb, sizeof(bb), babystep_total, 2, true);
      snprintf(cmd, sizeof(cmd), "calib.tBaby.txt=\"%s\"", bb);
      tjc_send(cmd);
    }
  }

  if (is_cmd(line, "M1021")) {
    float s = 2; parse_param(line, 'S', s);
    if ((int)s == 1)      ExtUI::injectCommands(F("M104 T0 S200\nM104 T1 S200\nM140 S60"));
    else if ((int)s == 0) ExtUI::injectCommands(F("M104 T0 S240\nM104 T1 S240\nM140 S90"));
    else                  ExtUI::injectCommands(F("M104 T0 S0\nM104 T1 S0\nM140 S0\nM84"));
    return;
  }

  if (is_cmd(line, "M1031")) { ExtUI::pausePrint(); return; }
  if (is_cmd(line, "M1032")) { ExtUI::resumePrint(); return; }
  if (is_cmd(line, "M1033")) { ExtUI::stopPrint(); return; }

  if (line[0] == 'G' || line[0] == 'M' || line[0] == 'T') {
    queue.enqueue_one_now(line);
  }
}

namespace ExtUI {
  void onStartup() {
    OUT_WRITE(PE3, LOW);
    beep_active = false;
    tjc_uart_init(TJC_BAUDRATE);
    tl_esp32_init();
    tjc_send_empty();
    tjc_send("sleep=0");
    tjc_send("bkcmd=0");
    last_status_ms = millis();
  }

  void onIdle() {
    if (beep_active && ELAPSED(millis(), beep_off_ms)) {
      tjc_beep_stop();
    }
    while (tjc_uart_avail()) {
      const uint8_t raw = (uint8_t)tjc_uart_read();
      tjc_record_rx(raw);

      if (!in_bin_frame && raw == 0x07) {
        tjc_click_beep(18);
        continue;
      }

      if (in_bin_frame) {
        if (raw == 0xFF) {
          if (++ff_count >= 3) {
            in_bin_frame = false;
            ff_count = 0;
          }
        } else {
          ff_count = 0;
        }
        continue;
      }

      if (raw == 0xFF || raw >= 0x7F || (raw < 0x20 && raw != '\r' && raw != '\n')) {
        rx_len = 0;
        rx_overflow = false;
        in_bin_frame = true;
        ff_count = (raw == 0xFF) ? 1 : 0;
        continue;
      }

      if (raw == '\r' || raw == '\n') {
        if (rx_len > 0 && !rx_overflow) {
          rx_buf[rx_len] = '\0';
          handle_tjc_line(rx_buf);
        }
        rx_len = 0;
        rx_overflow = false;
      } else {
        if (rx_len < sizeof(rx_buf) - 1) {
          rx_buf[rx_len++] = (char)raw;
        } else {
          rx_overflow = true;
        }
      }
    }

    if (!tjc_quiet) {
      const millis_t now = millis();
      if (!settings_pushed && now > 2500) {
        tjc_push_settings();
        settings_pushed = true;
      }
      if (settings_dirty_ms && ELAPSED(now, settings_dirty_ms)) {
        settings_dirty_ms = 0;
        tjc_push_settings();
      }
      if (now - last_status_ms >= 500) {
        last_status_ms = now;
        tjc_push_status();
      }
    }
    tl_esp32_idle();
  }

  void onPrinterKilled(FSTR_P const error, FSTR_P const component) { (void)error; (void)component; }
  void onMediaInserted() { if (!tjc_quiet) tjc_push_files(0); }
  void onMediaError() {}
  void onMediaRemoved() {}
  void onPlayTone(const uint16_t frequency, const uint16_t duration) { (void)frequency; (void)duration; }
  void onPrintTimerStarted() { if (!tjc_quiet) tjc_send("page printing"); }
  void onPrintTimerPaused() {}
  void onPrintTimerStopped() { if (!tjc_quiet) tjc_send("page main"); }
  void onFilamentRunout(const extruder_t extruder) { (void)extruder; }
  void onUserConfirmRequired(const char * const msg) { (void)msg; }
  void onStatusChanged(const char * const msg) { (void)msg; }
  void onHomingStart() {}
  void onHomingDone() {}
  void onPrintDone() { if (!tjc_quiet) tjc_send("page main"); }
  void onFactoryReset() { tjc_mark_settings_dirty(); }
  void onStoreSettings(char *buff) { (void)buff; }
  void onLoadSettings(const char *buff) { (void)buff; }
  void onPostprocessSettings() { tjc_mark_settings_dirty(); }
  void onSettingsStored(const bool success) { if (success) tjc_mark_settings_dirty(); }
  void onSettingsLoaded(const bool success) { if (success) tjc_mark_settings_dirty(); }
}

#endif // EXTENSIBLE_UI
