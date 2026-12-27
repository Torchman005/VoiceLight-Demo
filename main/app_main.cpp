#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/queue.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"

static const char *TAG = "VoiceLight";
static constexpr gpio_num_t PIN_I2S_SCK = GPIO_NUM_5;
static constexpr gpio_num_t PIN_I2S_WS  = GPIO_NUM_6;
static constexpr gpio_num_t PIN_I2S_SD  = GPIO_NUM_7;
static i2s_chan_handle_t rx_channel;
static const esp_afe_sr_iface_t *afe;
static esp_afe_sr_data_t *afe_data;
static volatile bool command_mode = false;
static srmodel_list_t *sr_models;
static QueueHandle_t action_queue;
void ble_control_init(QueueHandle_t queue);
void servo_action(unsigned pulse_us);

static void servo_action_task(void *) {
    uint8_t command;
    while (true) {
        if (xQueueReceive(action_queue, &command, portMAX_DELAY) == pdTRUE) {
            if (command == 1) servo_action(1400);
            else if (command == 2) servo_action(1600);
        }
    }
}

void servo_init();
void servo_move_us(unsigned pulse_us);
void servo_action(unsigned pulse_us);

static i2s_chan_handle_t speaker;
static TaskHandle_t speaker_task;

static constexpr float PROMPT_PEAK = 7200.f; // 22% of signed 16-bit full scale
static void play_prompt(void *) {
    // Identical stereo slots work with left, right or mixed mono output.
    static int16_t frames[1600 * 2];
    while (true) {
        uint32_t hz = 0;
        xTaskNotifyWait(0, UINT32_MAX, &hz, portMAX_DELAY);
        for (int i = 0; i < 1600; ++i) {
            float gain = i < 80 ? i / 80.f : (1600 - i) / 1520.f;
            int16_t sample = (int16_t)(PROMPT_PEAK * gain * sinf(6.2831853f * hz * i / 16000.f));
            frames[2*i] = frames[2*i+1] = sample;
        }
        size_t sent = 0;
        esp_err_t err = i2s_channel_write(speaker, frames, sizeof(frames), &sent, 300);
        if (err != ESP_OK || sent != sizeof(frames)) {
            ESP_LOGW(TAG, "Prompt write failed: %s, %u bytes", esp_err_to_name(err), (unsigned)sent);
        } else {
            ESP_LOGI(TAG, "Prompt queued: %u Hz", (unsigned)hz);
        }
    }
}

static void speaker_init() {
    i2s_chan_config_t tx = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    tx.auto_clear_after_cb = true; // Silence between prompts, never loop the last buffer.
    tx.dma_desc_num = 4;
    tx.dma_frame_num = 80;
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED, .bclk = GPIO_NUM_15, .ws = GPIO_NUM_16,
            .dout = GPIO_NUM_17, .din = I2S_GPIO_UNUSED, .invert_flags = {},
        },
    };
    esp_err_t err = i2s_new_channel(&tx, &speaker, nullptr);
    if (err == ESP_OK) err = i2s_channel_init_std_mode(speaker, &cfg);
    if (err == ESP_OK) err = i2s_channel_enable(speaker);
    if (err == ESP_OK && xTaskCreate(play_prompt, "prompt", 4096, nullptr, 4, &speaker_task) != pdPASS)
        err = ESP_ERR_NO_MEM;
    if (err != ESP_OK) ESP_LOGW(TAG, "Speaker unavailable: %s", esp_err_to_name(err));
}

static void prompt(uint32_t hz) {
    if (speaker_task) xTaskNotify(speaker_task, hz, eSetValueWithOverwrite);
}

static void microphone_feed_task(void *) {
    const int chunk = afe->get_feed_chunksize(afe_data);
    int32_t *raw = (int32_t *)heap_caps_malloc(chunk * sizeof(int32_t), MALLOC_CAP_8BIT);
    int16_t *pcm = (int16_t *)heap_caps_malloc(chunk * sizeof(int16_t), MALLOC_CAP_8BIT);
    if (!raw || !pcm) {
        ESP_LOGE(TAG, "Not enough memory for microphone buffers");
        vTaskDelete(nullptr);
        return;
    }
    unsigned diag_chunks = 0;
    while (true) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(rx_channel, raw, chunk * sizeof(int32_t), &bytes_read, portMAX_DELAY);
        if (err != ESP_OK || bytes_read < chunk * sizeof(int32_t)) continue;
        // INMP441 L/R is tied to GND, so capture the left slot. Convert signed 24-bit
        // audio carried in a 32-bit I2S slot to the 16-bit PCM required by ESP-SR.
        uint32_t sum_abs = 0;
        uint32_t peak = 0;
        for (int i = 0; i < chunk; ++i) {
            pcm[i] = (int16_t)(raw[i] >> 13);
            int32_t magnitude = pcm[i] < 0 ? -(int32_t)pcm[i] : (int32_t)pcm[i];
            sum_abs += (uint32_t)magnitude;
            if ((uint32_t)magnitude > peak) peak = (uint32_t)magnitude;
        }
        if (++diag_chunks >= 64) {
            ESP_LOGI(TAG, "Mic level: peak=%u avg_abs=%u", peak, sum_abs / (uint32_t)chunk);
            diag_chunks = 0;
        }
        afe->feed(afe_data, pcm);
    }
}

static void recognition_task(void *) {
    char *mn_name = esp_srmodel_filter(sr_models, ESP_MN_PREFIX, ESP_MN_CHINESE);
    if (!mn_name) {
        ESP_LOGE(TAG, "Chinese MultiNet model not found");
        vTaskDelete(nullptr);
        return;
    }
    esp_mn_iface_t *mn = esp_mn_handle_from_name(mn_name);
    model_iface_data_t *mn_data = mn->create(mn_name, 5000);
    if (!mn_data) {
        ESP_LOGE(TAG, "Could not create MultiNet");
        vTaskDelete(nullptr);
        return;
    }
    esp_mn_commands_clear();
    ESP_ERROR_CHECK(esp_mn_commands_add(1, "kai deng"));
    ESP_ERROR_CHECK(esp_mn_commands_add(2, "guan deng"));
    esp_mn_error_t *cmd_err = esp_mn_commands_update();
    if (cmd_err && cmd_err->num) ESP_LOGW(TAG, "Some commands could not be loaded");
    mn->print_active_speech_commands(mn_data);
    prompt(880);
    ESP_LOGI(TAG, "Listening for wake word, then kai deng / guan deng");

    while (true) {
        afe_fetch_result_t *r = afe->fetch(afe_data);
        if (!r || r->ret_value == ESP_FAIL) continue;
        if (r->wakeup_state == WAKENET_DETECTED) {
            ESP_LOGI(TAG, "Wake word detected");
            prompt(1200);
            command_mode = true;
            mn->clean(mn_data);
        }
        if (command_mode) {
            esp_mn_state_t state = mn->detect(mn_data, r->data);
            if (state == ESP_MN_STATE_DETECTED) {
                esp_mn_results_t *result = mn->get_results(mn_data);
                if (result && result->num > 0) {
                    ESP_LOGI(TAG, "Recognized command: %s (id=%d, score=%.2f)",
                             result->string, result->command_id[0], result->prob[0]);
                    if (result->command_id[0] == 1) {
                        ESP_LOGI(TAG, "Open light: servo to first position");
                        const uint8_t command = 1;
                        xQueueSend(action_queue, &command, 0);
                    } else if (result->command_id[0] == 2) {
                        ESP_LOGI(TAG, "Close light: servo to second position");
                        const uint8_t command = 2;
                        xQueueSend(action_queue, &command, 0);
                    }
                }
                command_mode = false;
                afe->enable_wakenet(afe_data);
                ESP_LOGI(TAG, "Waiting for wake word again");
            } else if (state == ESP_MN_STATE_TIMEOUT) {
                ESP_LOGI(TAG, "Command timeout; waiting for wake word again");
                command_mode = false;
                afe->enable_wakenet(afe_data);
            }
        }
    }
}

extern "C" void app_main(void) {
    servo_init();
    action_queue = xQueueCreate(4, sizeof(uint8_t));
    ESP_ERROR_CHECK(action_queue ? ESP_OK : ESP_ERR_NO_MEM);
    if (xTaskCreate(servo_action_task, "servo_action", 3072, nullptr, 4, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Could not create servo action task");
        return;
    }
    ble_control_init(action_queue);
    i2s_chan_config_t channel_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&channel_cfg, nullptr, &rx_channel));
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_I2S_SCK,
            .ws = PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = PIN_I2S_SD,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_channel, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_channel));

    speaker_init();
    sr_models = esp_srmodel_init("model");
    if (!sr_models) {
        ESP_LOGE(TAG, "Could not load model partition");
        return;
    }
    afe_config_t *cfg = afe_config_init("M", sr_models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
    if (!cfg) {
        ESP_LOGE(TAG, "Could not create AFE configuration");
        return;
    }
    afe = esp_afe_handle_from_config(cfg);
    afe_data = afe->create_from_config(cfg);
    afe_config_free(cfg);
    if (!afe_data) {
        ESP_LOGE(TAG, "Could not create AFE");
        return;
    }
    const int wake_threshold_result = afe->set_wakenet_threshold(afe_data, 1, 0.50f);
    ESP_LOGI(TAG, "WakeNet threshold set to 0.50 (result=%d)", wake_threshold_result);
    xTaskCreatePinnedToCore(microphone_feed_task, "mic_feed", 4096, nullptr, 5, nullptr, 0);
    xTaskCreatePinnedToCore(recognition_task, "recognize", 8192, nullptr, 5, nullptr, 1);
}









