/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: parts.c
 * Description: A firmware that serves the example's program and uses the
 *              board's other parts beside it, for tests/parts_test.py: the
 *              flash, the microSD card, a timer and core 1, and with RADIO the
 *              Wi-Fi and Bluetooth's pads. What it finds is in its report.
 */
#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hello_rom.h"
#include "mdfw.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romemul.h"
#include "sd_card.h"
#ifdef RADIO
#include "lwip/apps/http_client.h"
#include "pico/cyw43_arch.h"
#include "uni.h"
#endif

#define COUNT_AT 0x200000u /* in the flash: how many runs it has seen */

static uint8_t s_rom[ROM_SIZE] __attribute__((aligned(ROM_SIZE)));
static uint32_t s_runs, s_ticks, s_core1, s_entries, s_read_bytes;
static int s_mount = -1, s_write = -1, s_read = -1, s_free = -1;
static uint32_t s_drivers = 99;
static char s_text[32];

static bool tick(repeating_timer_t *t) {
  (void)t;
  s_ticks++;
  return true;
}

static uint32_t s_stack[512];
static void core1(void) {
  for (;;) s_core1 += multicore_fifo_pop_blocking();
}

static void flash(void) {
  static uint8_t page[FLASH_PAGE_SIZE];
  memcpy(&s_runs, (const void *)(XIP_BASE + COUNT_AT), sizeof(s_runs));
  s_runs++; /* from 0xFFFFFFFF, blank, to 0 */
  memset(page, 0xFF, sizeof(page));
  memcpy(page, &s_runs, sizeof(s_runs));
  const uint32_t irqs = save_and_disable_interrupts();
  flash_range_erase(COUNT_AT, FLASH_SECTOR_SIZE);
  flash_range_program(COUNT_AT, page, sizeof(page));
  restore_interrupts(irqs);
}

static void card(void) {
  static FATFS fs;
  static FIL f;
  DIR d;
  FILINFO info;
  UINT n = 0;
  s_drivers = (uint32_t)sd_get_num();
  s_mount = f_mount(&fs, "0:", 1);
  s_read = f_open(&f, "0:/HELLO.TXT", FA_READ); /* hello.txt, there */
  if (s_read == FR_OK) {
    f_read(&f, s_text, sizeof(s_text) - 1, &n);
    f_close(&f);
  }
  s_read_bytes = n;
  s_write = f_open(&f, "/out/run.txt", FA_WRITE | FA_CREATE_ALWAYS);
  if (s_write == FR_NO_PATH && f_mkdir("/out") == FR_OK) {
    s_write = f_open(&f, "/out/run.txt", FA_WRITE | FA_CREATE_ALWAYS);
  }
  if (s_write == FR_OK) {
    f_printf(&f, "run %u\n", (unsigned)s_runs);
    f_close(&f);
  }
  DWORD clusters;
  FATFS *of;
  s_free = f_getfree("0:", &clusters, &of);
  if (f_opendir(&d, "/") == FR_OK) {
    while (f_readdir(&d, &info) == FR_OK && info.fname[0]) s_entries++;
    f_closedir(&d);
  }
}

#ifdef RADIO
static int s_joined = 99, s_stations = 99;
static uint32_t s_http, s_body, s_pads, s_pad_buttons;
static int32_t s_pad_x;

static err_t on_body(void *arg, struct altcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)arg;
  (void)err;
  if (p) {
    s_body += p->tot_len;
    altcp_recved(pcb, p->tot_len);
    pbuf_free(p);
  }
  return ERR_OK;
}
static void on_done(void *arg, httpc_result_t result, u32_t len, u32_t status, err_t err) {
  (void)arg;
  (void)len;
  (void)err;
  s_http = result == HTTPC_RESULT_OK ? status : 1000u + (uint32_t)result;
}

static void pad_init(int argc, const char **argv) {
  (void)argc;
  (void)argv;
}
static void pad_scan(void) { uni_bt_start_scanning_and_autoconnect_unsafe(); }
static uni_error_t pad_found(bd_addr_t addr, const char *name, uint16_t cod, uint8_t rssi) {
  (void)addr;
  (void)name;
  (void)cod;
  (void)rssi;
  return UNI_ERROR_SUCCESS;
}
static void pad_on(uni_hid_device_t *d) {
  (void)d;
  s_pads++;
}
static void pad_off(uni_hid_device_t *d) {
  (void)d;
  s_pads--;
}
static uni_error_t pad_ready(uni_hid_device_t *d) {
  (void)d;
  return UNI_ERROR_SUCCESS;
}
static void pad_data(uni_hid_device_t *d, uni_controller_t *ctl) {
  (void)d;
  s_pad_buttons = ctl->gamepad.buttons;
  s_pad_x = ctl->gamepad.axis_x;
}
static const uni_property_t *pad_property(uni_property_idx_t idx) {
  (void)idx;
  return NULL;
}
static void pad_event(uni_platform_oob_event_t event, void *data) {
  (void)event;
  (void)data;
}
static struct uni_platform s_platform = {.name = "Parts",
                                         .init = pad_init,
                                         .on_init_complete = pad_scan,
                                         .on_device_discovered = pad_found,
                                         .on_device_connected = pad_on,
                                         .on_device_disconnected = pad_off,
                                         .on_device_ready = pad_ready,
                                         .on_controller_data = pad_data,
                                         .get_property = pad_property,
                                         .on_oob_event = pad_event};

static void radio(void) {
  if (cyw43_arch_init()) return;
  uni_platform_set_custom(&s_platform);
  uni_init(0, NULL);
  if (mdfw_option("ap")) {
    cyw43_arch_enable_ap_mode("Parts", "password", CYW43_AUTH_WPA2_AES_PSK);
    cyw43_wifi_ap_get_stas(&cyw43_state, &s_stations, NULL);
    return;
  }
  cyw43_arch_enable_sta_mode();
  s_joined = cyw43_arch_wifi_connect_timeout_ms("any", "password", CYW43_AUTH_WPA2_AES_PSK, 10000);
  if (s_joined) return;
  static httpc_connection_t settings = {.result_fn = on_done};
  httpc_state_t *state;
  httpc_get_file_dns("10.0.2.2", (u16_t)mdfw_option_int("port", 0), "/", &settings, on_body, NULL,
                     &state);
}
#endif

int main(void) {
  stdio_init_all();
  memcpy(s_rom, rom_pal, ROM_SIZE);
  if (!romemul_start(s_rom)) panic("the ROM is not served");
  static repeating_timer_t timer;
  add_repeating_timer_ms(100, tick, NULL, &timer);
  multicore_launch_core1_with_stack(core1, s_stack, sizeof(s_stack));
  flash();
  card();
#ifdef RADIO
  radio();
#endif
  for (;;) {
#ifdef RADIO
    cyw43_arch_poll();
#endif
    sleep_ms(10);
    multicore_fifo_push_blocking(1);
  }
}
