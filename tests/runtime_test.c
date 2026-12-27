/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: runtime_test.c
 * Description: Checks the runtime on its own: the plugin interface,
 *              options, the log, flash rules and FatFs on a host folder.
 *              The checks are the firmware's main(). turns_test.c has the
 *              cores and the clock.
 *
 *   runtime_test <empty scratch folder>
 */
#include <sys/stat.h>

#include "console.h"
#include "ff.h"
#include "hardware/flash.h"
#include "pico/stdlib.h"
#include "runtime.h"

static bool s_done;

static void app_main(void) {
  /* Options */
  CHECK(mdfw_option_int("a", 0) == 1);
  CHECK(strcmp(mdfw_option("b"), "last") == 0);
  CHECK(strcmp(mdfw_option("flag"), "1") == 0);
  CHECK(strcmp(mdfw_option("empty"), "") == 0);
  CHECK(strcmp(mdfw_option("sd"), "x") == 0); /* after a semicolon */
  CHECK(mdfw_option("missing") == NULL);

  mdfw_log("logged %d", 42);
  CHECK(logged("test: logged 42"));

  /* Flash */
  CHECK(mdfw_flash[0] == 0xff);
  uint8_t page[FLASH_PAGE_SIZE];
  memset(page, 0x0f, sizeof(page));
  flash_range_program(0x1000, page, sizeof(page));
  memset(page, 0xf3, sizeof(page));
  flash_range_program(0x1000, page, sizeof(page));
  CHECK(mdfw_flash[0x1000] == 0x03); /* bits only clear */
  flash_range_erase(0x1000, FLASH_SECTOR_SIZE);
  CHECK(mdfw_flash[0x1000] == 0xff);
  CHECK((uintptr_t)&mdfw_flash[0x2000] - XIP_BASE == 0x2000);

  /* FatFs: create, ignore case, append, list, stat, rename, delete */
  FATFS fs;
  FIL f;
  UINT n;
  char buf[64];
  CHECK(f_mount(&fs, "", 1) == FR_OK);
  CHECK(f_open(&f, "0:/ROTT/Test.TXT", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
  CHECK(f_write(&f, "hello", 5, &n) == FR_OK && n == 5);
  CHECK(f_close(&f) == FR_OK);
  CHECK(f_open(&f, "/rott/test.txt", FA_WRITE | FA_OPEN_APPEND) == FR_OK);
  CHECK(f_printf(&f, " %s", "world") == 6);
  f_close(&f);
  CHECK(f_open(&f, "/rott/TEST.TXT", FA_READ) == FR_OK);
  CHECK(f_size(&f) == 11);
  CHECK(f_read(&f, buf, sizeof(buf), &n) == FR_OK && n == 11);
  buf[n] = 0;
  CHECK(strcmp(buf, "hello world") == 0 && f_eof(&f));
  f_close(&f);
  CHECK(f_open(&f, "/rott/none.txt", FA_READ) == FR_NO_FILE);
  /* With the power cut, a file is as long as when it was last synced. */
  FIL g;
  CHECK(f_open(&f, "/cut.txt", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
  CHECK(f_open(&g, "/new.txt", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
  f_puts("kept", &f);
  CHECK(f_sync(&f) == FR_OK);
  f_puts(", lost", &f);
  f_puts("lost", &g);
  /* Two FILs of one file: what either syncs or closes is there. */
  FIL one, two;
  CHECK(f_open(&one, "/two.txt", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
  CHECK(f_open(&two, "/two.txt", FA_WRITE) == FR_OK);
  f_puts("closed", &two);
  CHECK(f_close(&two) == FR_OK);
  mdfw_runtime_fatfs_forget(true);
  FILINFO cut;
  CHECK(f_stat("/two.txt", &cut) == FR_OK && cut.fsize == 6 && f_unlink("/two.txt") == FR_OK);
  CHECK(f_stat("/cut.txt", &cut) == FR_OK && cut.fsize == 4);
  CHECK(f_stat("/new.txt", &cut) == FR_OK && cut.fsize == 0);
  CHECK(f_unlink("/cut.txt") == FR_OK && f_unlink("/new.txt") == FR_OK);
  CHECK(f_open(&f, "/nowhere/x.txt", FA_READ) == FR_NO_PATH);
  DIR d;
  FILINFO fi;
  CHECK(f_opendir(&d, "/ROTT") == FR_OK);
  CHECK(f_readdir(&d, &fi) == FR_OK && strcmp(fi.fname, "Test.TXT") == 0 &&
        fi.fsize == 11 && !(fi.fattrib & AM_DIR));
  CHECK(f_readdir(&d, &fi) == FR_OK && fi.fname[0] == 0);
  f_closedir(&d);
  CHECK(f_chdir("/rott") == FR_OK);
  CHECK(f_stat("test.txt", &fi) == FR_OK && fi.fsize == 11);
  CHECK(f_rename("test.txt", "renamed.txt") == FR_OK);
  CHECK(f_unlink("/Rott/RENAMED.TXT") == FR_OK);
  CHECK(f_stat("renamed.txt", &fi) == FR_NO_FILE);

  s_done = true;
}

const mdfw_app_t mdfw_app = {.name = "test", .version = "v0", .main = app_main};

int main(int argc, char **argv) {
  const char *sd = argc > 1 ? argv[1] : "/tmp/emumd2600-test";
  char path[1024];
  mkdir(sd, 0777);
  snprintf(path, sizeof(path), "%s/Rott", sd);
  mkdir(path, 0777);

  s_console.sd_dir = sd;
  CHECK(console_on("a=1\nb=hello world\nflag;sd=x\nb=last;empty=") == 0);
  CHECK(s_plugin->abi == EMUMD2600_PLUGIN_ABI && strcmp(s_plugin->name, "test") == 0);
  CHECK(s_done);
  s_plugin->power_off();

  s_console.abi++; /* another version's emulator */
  CHECK(s_plugin->power_on(&s_console, 0) != 0);
  return test_result("runtime_test");
}
