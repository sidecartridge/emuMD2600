/*
 * Copyright (C) 2026 Neil Rackett
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * main.c - the Wi-Fi example: a board's app that joins a network, fetches a
 * web page and shows its HTTP status on the TV. SELECT fetches it again. It
 * serves a page of its own on port 80, too.
 *
 * The 2600 program (rom/net.asm) draws three characters and a colour from the
 * end of the ROM, each frame, so the firmware shows something by writing there.
 *
 * It is plain Pico W code, with cyw43_arch and lwIP's HTTP client, from
 * EmuMD's Wi-Fi example (github.com/neilrackett/emumd at b2d60ff).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hardware/gpio.h"
#include "lwip/apps/http_client.h"
#include "lwip/tcp.h"
#include "net_rom.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "romemul.h"
#include "settings.h"

/* Any will do in emuMD2600; a real firmware would keep the user's in flash. */
#define WIFI_SSID "emuMD2600"
#define WIFI_PASSWORD "emumd2600"

/* The page to fetch; emu/mdfw_app.c sets another with -O url= */
const char *demo_url = "http://detectportal.firefox.com/success.txt";

#define SELECT_GPIO 1u
#define EMUL_LED_GPIO 4u

/* ------------------------------------------------------------------ */
/* What the TV shows                                                    */
/* ------------------------------------------------------------------ */

/* rom/net.asm has the same: the colour, and the playfield's three registers
 * for each of five rows, the last row first. */
#define COLOUR_AT 0xF00u
#define PLAYFIELD_AT 0xF10u
#define ROWS 5u

enum { BUSY, GOOD, BAD };
static const uint8_t s_colours[2][3] = {{0xB4, 0x54, 0x64}, {0x84, 0xC4, 0x44}}; /* PAL, NTSC */

static uint8_t s_rom[ROM_SIZE] __attribute__((aligned(ROM_SIZE)));
static bool s_ntsc_console;

/* 0 to 9, and a dash: three dots for each row, the first row on top. */
static const uint16_t s_font[11] = {075557, 026227, 071747, 071717, 055711, 074717,
                                    074757, 071111, 075757, 075717, 000700};

static void show(int colour, int number) {
  uint32_t rows[ROWS] = {0}; /* 20 dots, the first one in bit 0 */
  for (unsigned c = 0; c < 3; c++) {
    const unsigned digit = number < 0 ? 10u : (unsigned)number / (c == 0 ? 100 : c == 1 ? 10 : 1) % 10u;
    for (unsigned row = 0; row < ROWS; row++) {
      const unsigned dots = s_font[digit] >> 3u * (ROWS - 1u - row) & 7u;
      for (unsigned x = 0; x < 3; x++) {
        if (dots & 4u >> x) rows[row] |= 1u << (4u + 4u * c + x);
      }
    }
  }
  for (unsigned row = 0; row < ROWS; row++) {
    uint8_t pf[3] = {0};
    for (unsigned x = 0; x < 20; x++) {
      if (!(rows[row] >> x & 1u)) continue;
      if (x < 4) pf[0] |= 0x10u << x;
      else if (x < 12) pf[1] |= 0x80u >> (x - 4);
      else pf[2] |= 1u << (x - 12);
    }
    for (unsigned i = 0; i < 3; i++) s_rom[PLAYFIELD_AT + i * ROWS + ROWS - 1u - row] = pf[i];
  }
  s_rom[COLOUR_AT] = s_colours[s_ntsc_console][colour];
}

/* For a run's report (mdfw.ini). */
static uint32_t s_answers, s_status, s_bytes;

/* ------------------------------------------------------------------ */
/* Fetching a page                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
  bool done;
  httpc_result_t result;
  u32_t status;
  size_t bytes;
  char text[2048]; /* the start of the page */
  size_t len;
} fetch_t;

static fetch_t s_page;
static httpc_connection_t s_settings;

static err_t on_body(void *arg, struct altcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)err;
  fetch_t *f = arg;
  if (!p) return ERR_OK;
  f->bytes += p->tot_len;
  const size_t room = sizeof(f->text) - 1 - f->len;
  f->len += pbuf_copy_partial(p, f->text + f->len, (u16_t)(room < p->tot_len ? room : p->tot_len), 0);
  f->text[f->len] = 0;
  altcp_recved(pcb, p->tot_len); /* make room for more */
  pbuf_free(p);
  return ERR_OK;
}

static void on_done(void *arg, httpc_result_t result, u32_t rx_content_len, u32_t srv_res,
                    err_t err) {
  (void)rx_content_len;
  (void)err;
  fetch_t *f = arg;
  f->result = result;
  f->status = srv_res;
  f->done = true;
}

/* http://host[:port][/path] */
static bool parse_url(const char *url, char *host, size_t hostlen, u16_t *port,
                      const char **path) {
  if (strncmp(url, "http://", 7) != 0) return false;
  const char *h = url + 7;
  const char *slash = strchr(h, '/');
  const char *end = slash ? slash : h + strlen(h);
  const char *colon = memchr(h, ':', (size_t)(end - h));
  const size_t n = (size_t)((colon ? colon : end) - h);
  if (n == 0 || n >= hostlen) return false;
  memcpy(host, h, n);
  host[n] = 0;
  *port = colon ? (u16_t)atoi(colon + 1) : 80;
  *path = slash ? slash : "/";
  return true;
}

static void fetch(void) {
  char host[64];
  u16_t port;
  const char *path;
  show(BUSY, -1);
  s_status = s_bytes = 0;
  if (!parse_url(demo_url, host, sizeof(host), &port, &path)) {
    printf("not an http:// URL: %s\n", demo_url);
    show(BAD, 0);
    return;
  }
  memset(&s_page, 0, sizeof(s_page));
  memset(&s_settings, 0, sizeof(s_settings));
  s_settings.result_fn = on_done;
  httpc_state_t *state;
  cyw43_arch_lwip_begin();
  const err_t err = httpc_get_file_dns(host, port, path, &s_settings, on_body, &s_page, &state);
  cyw43_arch_lwip_end();
  /* lwIP's HTTP client gives up by itself, after 15 s of silence. */
  while (err == ERR_OK && !s_page.done) {
    cyw43_arch_poll();
    cyw43_arch_wait_for_work_until(make_timeout_time_ms(1000));
  }
  if (err != ERR_OK || s_page.result != HTTPC_RESULT_OK) {
    printf("%s: failed (lwIP error %d, result %d)\n", demo_url, err, s_page.result);
    show(BAD, 0);
    return;
  }
  s_status = s_page.status;
  s_bytes = (uint32_t)s_page.bytes;
  printf("%s: HTTP %lu, %lu bytes: %.*s\n", demo_url, (unsigned long)s_page.status,
         (unsigned long)s_page.bytes, (int)strcspn(s_page.text, "\r\n"), s_page.text);
  show(s_page.status / 100 == 2 ? GOOD : BAD, (int)s_page.status);
}

/* ------------------------------------------------------------------ */
/* Being fetched from: a web page of its own, on port 80                */
/* ------------------------------------------------------------------ */

static err_t on_request(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)err;
  if (!p) { /* the other side has gone */
    tcp_close(pcb);
    return ERR_OK;
  }
  tcp_recved(pcb, p->tot_len);
  pbuf_free(p);
  if (arg) return ERR_OK; /* answered already */
  char reply[160];
  snprintf(reply, sizeof(reply),
           "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n"
           "Hello from the Multi-device (pages fetched: %u)\n",
           (unsigned)s_answers);
  tcp_arg(pcb, pcb);
  tcp_write(pcb, reply, (u16_t)strlen(reply), TCP_WRITE_FLAG_COPY);
  tcp_close(pcb); /* once it is sent */
  return ERR_OK;
}

static err_t on_connect(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  if (err != ERR_OK || !pcb) return ERR_VAL;
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, on_request);
  return ERR_OK;
}

static void serve(void) {
  cyw43_arch_lwip_begin();
  struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
  if (pcb && tcp_bind(pcb, IP_ANY_TYPE, 80) == ERR_OK) {
    pcb = tcp_listen(pcb);
    tcp_accept(pcb, on_connect);
  }
  cyw43_arch_lwip_end();
}

/* ------------------------------------------------------------------ */
/* The app                                                              */
/* ------------------------------------------------------------------ */

int main(void) {
  stdio_init_all();
  gpio_init(SELECT_GPIO);
  gpio_pull_down(SELECT_GPIO);
  gpio_init(EMUL_LED_GPIO);
  gpio_set_dir(EMUL_LED_GPIO, GPIO_OUT);
  const char *tv = settings_get("TV_STANDARD");
  s_ntsc_console = tv && strcmp(tv, "NTSC") == 0;
  memcpy(s_rom, s_ntsc_console ? rom_ntsc : rom_pal, ROM_SIZE);
  show(BUSY, -1);
  if (!romemul_start(s_rom)) panic("the ROM is not served");
  gpio_put(EMUL_LED_GPIO, 1);

  int rc = cyw43_arch_init();
  if (rc == 0) {
    cyw43_arch_enable_sta_mode();
    rc = cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK,
                                            30000);
  }
  if (rc != 0) {
    printf("could not join %s (error %d)\n", WIFI_SSID, rc);
    show(BAD, -1);
    for (;;) sleep_ms(1000);
  }
  printf("joined %s as %s\n", WIFI_SSID,
         ip4addr_ntoa(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA])));
  serve();

  bool pressed = true; /* the first fetch is as if SELECT had been pressed */
  for (;;) {
    if (pressed) {
      fetch();
      s_answers++;
      while (gpio_get(SELECT_GPIO)) sleep_ms(20);
    }
    cyw43_arch_poll();
    cyw43_arch_wait_for_work_until(make_timeout_time_ms(20));
    pressed = gpio_get(SELECT_GPIO);
  }
}
