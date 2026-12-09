// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Frotz for the Tanmatsu: starts the badge, mounts the SD card, shows the
// list of stories and runs the one the player chooses in a task of its own.

#include <stdio.h>
#include <sys/stat.h>

#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/storage.h"
#include "crashlog.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "frotz_tanmatsu.h"
#include "nvs_flash.h"
#include "sdlog.h"

static char const TAG[] = "main";

// The BSP owns the SD card. A card that was busy in the launcher a moment
// ago can need a second try.
static esp_err_t mount_sd_card(void) {
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 3; attempt++) {
        err = bsp_storage_mount_advanced(BSP_STORAGE_TYPE_SDCARD, TM_SD_MOUNT, 10, false);
        if (err == ESP_OK) {
            return ESP_OK;
        }
        ESP_LOGW(TAG, "SD mount attempt %d failed: %s", attempt + 1, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    return err;
}

static void story_task(void* arg) {
    (void)arg;
    const char* story = tm_pick_story();
    if (story == NULL) {
        tm_leave();
    }
    tm_run_story(story);
}

void app_main(void) {
    // A run after a crash. In the debug build it reports the crash and goes
    // to the launcher (crashlog.c). The release build keeps no report, but
    // must not start the story into the same crash again and again.
    const bool               crashed = crashlog_pending();
    const esp_reset_reason_t reason  = esp_reset_reason();
#ifdef FROTZ_RELEASE
    if (reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT) {
        bsp_device_restart_to_launcher();
        return;
    }
#endif

    esp_err_t res = nvs_flash_init();
    if (res == ESP_ERR_NVS_NO_FREE_PAGES || res == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
                .num_fbs                = 1,
            },
    };
    res = bsp_device_initialize(&bsp_configuration);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize BSP: %s", esp_err_to_name(res));
        return;
    }
    if (!tm_screen_init()) {
        ESP_LOGE(TAG, "No display");
        bsp_device_restart_to_launcher();
        return;
    }
    tm_input_init();

    if (mount_sd_card() != ESP_OK) {
        tm_screen_text(1, 2, "Frotz", 1, 9, 2);
        tm_screen_text(3, 2, "No SD card found.", 0, 9, 2);
        tm_screen_text(5, 2, "Frotz reads its stories from the folder frotz on the SD card,", 0, 9, 2);
        tm_screen_text(6, 2, "and keeps the saved games there.", 0, 9, 2);
        tm_screen_text(TM_ROWS - 2, 2, "Press a key to go back to the launcher.", 0, 11, 2);
        tm_screen_flush(false);
        tm_input_key(-1);
        bsp_device_restart_to_launcher();
        return;
    }

    mkdir(TM_STORY_DIR, 0777);
#ifndef FROTZ_RELEASE
    // No serial console on the Tanmatsu: the log goes to the card.
    sdlog_start(TM_STORY_DIR "/log.txt", TM_STORY_DIR "/log.old.txt");
    ESP_LOGI(TAG, "Frotz for Tanmatsu starting (reset reason %d)", (int)reason);
    crashlog_report();
    sdlog_flush();
#else
    (void)reason;
#endif
    if (crashed) {
        // This run only reports the crash of the previous one.
        tm_leave();
    }

    // The interpreter in a task with a large stack: Frotz keeps some big
    // buffers on it.
    xTaskCreatePinnedToCore(story_task, "frotz", 64 * 1024, NULL, 5, NULL, 1);
}
