// SPDX-License-Identifier: Apache-2.0
#include "app_recorder.h"

#include <stdio.h>
#include <string.h>

#include "app_recorder_internal.h"
#include "bsp/esp_mosaico.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"

#define SAMPLE_RATE_HZ     16000
#define SAMPLE_BITS        16
#define BYTES_PER_SECOND   (SAMPLE_RATE_HZ * SAMPLE_BITS / 8)
#define MAX_SECONDS        120
#define MIN_AUDIO_BYTES    (BYTES_PER_SECOND / 2)
#define WAV_HEADER_BYTES   44
#define MAX_AUDIO_BYTES    (BYTES_PER_SECOND * MAX_SECONDS)
#define CHUNK_BYTES        2048
#define MIC_GAIN_DB        30.0f
#define BUZZ_MS            60
#define WIFI_WAIT_MS       20000
#define TASK_STACK_BYTES   12288 /* TLS runs on this task. */
#define TASK_PRIORITY      5

static const char *TAG = "recorder";

static struct {
    app_recorder_callbacks_t callbacks;
    volatile bool cancel;  /* Throw away the current or unsent recording. */
    SemaphoreHandle_t toggle;
    esp_codec_dev_handle_t microphone;
    uint8_t *wav;          /* PSRAM: header followed by PCM samples. */
    size_t pending_bytes;  /* PCM bytes recorded but not yet processed. */
   note_result_t *result; /* PSRAM. */
} recorder;

static void report(app_recorder_state_t state, const char *title, const char *body)
{
    recorder.callbacks.status(state, title, body, recorder.callbacks.ctx);
}

static void buzz(void)
{
    if (bsp_motor_set(true) == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(BUZZ_MS));
        bsp_motor_set(false);
    }
}

static void put_le(uint8_t *at, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; ++i) {
        at[i] = (uint8_t)(value >> (8 * i));
    }
}

static void write_wav_header(uint8_t *header, uint32_t data_bytes)
{
    memcpy(header, "RIFF", 4);
    put_le(header + 4, data_bytes + WAV_HEADER_BYTES - 8, 4);
    memcpy(header + 8, "WAVEfmt ", 8);
    put_le(header + 16, 16, 4);               /* PCM format chunk size */
    put_le(header + 20, 1, 2);                /* PCM */
    put_le(header + 22, 1, 2);                /* mono */
    put_le(header + 24, SAMPLE_RATE_HZ, 4);
    put_le(header + 28, BYTES_PER_SECOND, 4);
    put_le(header + 32, SAMPLE_BITS / 8, 2);  /* block align */
    put_le(header + 34, SAMPLE_BITS, 2);
    memcpy(header + 36, "data", 4);
    put_le(header + 40, data_bytes, 4);
}

/* Record until the next toggle, a full buffer or a codec error. Returns PCM bytes. */
static size_t record(void)
{
    esp_codec_dev_sample_info_t format = {
        .sample_rate = SAMPLE_RATE_HZ,
        .bits_per_sample = SAMPLE_BITS,
        .channel = 1,
    };
    if (esp_codec_dev_open(recorder.microphone, &format) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "microphone open failed");
        return 0;
    }
    esp_codec_dev_set_in_gain(recorder.microphone, MIC_GAIN_DB);
    buzz();
    xSemaphoreTake(recorder.toggle, 0); /* Drop clicks made while starting. */
    report(APP_RECORDER_RECORDING, "Listening", "0:00");

    unsigned shown = 0;
    uint8_t *samples = recorder.wav + WAV_HEADER_BYTES;
    size_t used = 0;
    while (used + CHUNK_BYTES <= MAX_AUDIO_BYTES) {
        if (esp_codec_dev_read(recorder.microphone, samples + used, CHUNK_BYTES) !=
                ESP_CODEC_DEV_OK) {
            ESP_LOGE(TAG, "microphone read failed");
            break;
        }
        used += CHUNK_BYTES;
        const unsigned seconds = (unsigned)(used / BYTES_PER_SECOND);
        if (seconds != shown) {
            char clock[16];
            shown = seconds;
            snprintf(clock, sizeof(clock), "%u:%02u", seconds / 60, seconds % 60);
            report(APP_RECORDER_RECORDING, "Listening", clock);
        }
        if (xSemaphoreTake(recorder.toggle, 0) == pdTRUE) {
            break;
        }
    }
    esp_codec_dev_close(recorder.microphone);
    buzz();
    return used;
}

static esp_err_t process_pending(void)
{
    app_settings_t settings;
    if (app_store_load_settings(&settings) != ESP_OK) {
        snprintf(recorder.result->title, sizeof(recorder.result->title), "No API key");
        snprintf(recorder.result->body, sizeof(recorder.result->body),
                 "Hold the AI button to add one, then press it to send this note.");
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = ESP_ERR_TIMEOUT;
    if (note_wifi_wait(WIFI_WAIT_MS)) {
        write_wav_header(recorder.wav, recorder.pending_bytes);
        err = note_cloud_process(&settings, recorder.wav,
                                 WAV_HEADER_BYTES + recorder.pending_bytes, recorder.result);
    } else {
        snprintf(recorder.result->title, sizeof(recorder.result->title), "No Wi-Fi");
        snprintf(recorder.result->body, sizeof(recorder.result->body),
                 "Set up Wi-Fi in Vibe Mode.");
    }
    mbedtls_platform_zeroize(&settings, sizeof(settings));
    return err;
}

static void send_pending(void)
{
    report(APP_RECORDER_SENDING, "Transcribing", "This can take a moment.");
    const esp_err_t err = process_pending();
    if (err == ESP_OK) {
        recorder.pending_bytes = 0;
        recorder.callbacks.draft(recorder.result->title, recorder.result->text,
                                 recorder.result->priority, recorder.callbacks.ctx);
    } else {
        ESP_LOGW(TAG, "processing failed: %s", esp_err_to_name(err));
        report(APP_RECORDER_FAILED, recorder.result->title, recorder.result->body);
    }
    buzz();
}

static void drop_recording(const char *title)
{
    recorder.pending_bytes = 0;
    recorder.cancel = false;
    report(APP_RECORDER_READY, title, "");
}

static void handle_toggle(void)
{
    if (recorder.cancel) {
        drop_recording("Discarded");
        return;
    }
    if (recorder.pending_bytes) {
        send_pending(); /* Retry before overwriting an unsent recording. */
        return;
    }
    const size_t bytes = record();
    if (recorder.cancel) {
        drop_recording("Discarded");
        return;
    }
    if (bytes < MIN_AUDIO_BYTES) {
        drop_recording("Too short");
        return;
    }
    recorder.pending_bytes = bytes;
    send_pending();
}

static void recorder_task(void *unused)
{
    (void)unused;
    while (true) {
        xSemaphoreTake(recorder.toggle, portMAX_DELAY);
        handle_toggle();
        xSemaphoreTake(recorder.toggle, 0); /* Drop clicks made while sending. */
    }
}

static void on_click(void *button, void *unused)
{
    (void)button;
    (void)unused;
    recorder.callbacks.click(recorder.callbacks.ctx);
}

static void on_long_press(void *button, void *unused)
{
    (void)button;
    (void)unused;
    recorder.callbacks.hold(recorder.callbacks.ctx);
}

void app_recorder_cancel(void)
{
    recorder.cancel = true;
    app_recorder_toggle();
}

void app_recorder_toggle(void)
{
    if (recorder.toggle) {
        xSemaphoreGive(recorder.toggle);
    }
}

bool app_recorder_wait_network(uint32_t timeout_ms)
{
    return note_wifi_wait(timeout_ms);
}

esp_err_t app_recorder_start(const app_recorder_callbacks_t *callbacks)
{
    ESP_RETURN_ON_FALSE(callbacks && callbacks->status && callbacks->draft &&
                        callbacks->click && callbacks->hold,
                        ESP_ERR_INVALID_ARG, TAG, "callbacks");
    ESP_RETURN_ON_FALSE(!recorder.toggle, ESP_ERR_INVALID_STATE, TAG, "already started");
    recorder.callbacks = *callbacks;

    recorder.microphone = bsp_audio_codec_microphone_init();
    ESP_RETURN_ON_FALSE(recorder.microphone, ESP_FAIL, TAG, "microphone init failed");
    recorder.wav = heap_caps_malloc(WAV_HEADER_BYTES + MAX_AUDIO_BYTES, MALLOC_CAP_SPIRAM);
    recorder.result = heap_caps_calloc(1, sizeof(*recorder.result), MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(recorder.wav && recorder.result, ESP_ERR_NO_MEM, TAG, "no memory");
    recorder.toggle = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(recorder.toggle, ESP_ERR_NO_MEM, TAG, "no memory for semaphore");
    if (bsp_motor_init() != ESP_OK) {
        ESP_LOGW(TAG, "vibration motor unavailable");
    }
    const esp_err_t wifi = note_wifi_start();
    if (wifi != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi unavailable: %s", esp_err_to_name(wifi));
    }

    button_handle_t buttons[BSP_BUTTON_NUM] = {0};
    ESP_RETURN_ON_ERROR(bsp_iot_button_create(buttons, NULL, BSP_BUTTON_NUM), TAG, "button");
    ESP_RETURN_ON_ERROR(iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_SINGLE_CLICK,
                                               NULL, on_click, NULL), TAG, "click callback");
    ESP_RETURN_ON_ERROR(iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_LONG_PRESS_START,
                                               NULL, on_long_press, NULL), TAG, "hold callback");
    ESP_RETURN_ON_FALSE(xTaskCreate(recorder_task, "recorder", TASK_STACK_BYTES, NULL,
                                    TASK_PRIORITY, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}
