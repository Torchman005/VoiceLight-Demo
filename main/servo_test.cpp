#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static constexpr ledc_mode_t MODE = LEDC_LOW_SPEED_MODE;
static constexpr ledc_channel_t CHANNEL = LEDC_CHANNEL_0;
static constexpr const char *TAG_SERVO = "SG90";

void servo_init() {
    ledc_timer_config_t timer{};
    timer.speed_mode = MODE;
    timer.timer_num = LEDC_TIMER_0;
    timer.duty_resolution = LEDC_TIMER_14_BIT;
    timer.freq_hz = 50;
    timer.clk_cfg = LEDC_AUTO_CLK;
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t pin{};
    pin.gpio_num = GPIO_NUM_4;
    pin.speed_mode = MODE;
    pin.channel = CHANNEL;
    pin.timer_sel = timer.timer_num;
    pin.duty = 0;
    ESP_ERROR_CHECK(ledc_channel_config(&pin));
    ESP_LOGI(TAG_SERVO, "PWM ready on GPIO4; awaiting voice command");
}

void servo_move_us(unsigned pulse_us) {
    if (pulse_us < 1200 || pulse_us > 1800) {
        ESP_LOGE(TAG_SERVO, "Refusing unsafe pulse %u us", pulse_us);
        return;
    }
    const unsigned duty = (pulse_us * 16384U + 10000U) / 20000U;
    esp_err_t err = ledc_set_duty(MODE, CHANNEL, duty);
    if (err == ESP_OK) err = ledc_update_duty(MODE, CHANNEL);
    if (err == ESP_OK) ESP_LOGI(TAG_SERVO, "Position command: %u us", pulse_us);
    else ESP_LOGE(TAG_SERVO, "PWM update failed: %s", esp_err_to_name(err));
}

void servo_action(unsigned pulse_us) {
    // Timed rotation, not absolute positioning. Calibrate each return separately.
    constexpr unsigned travel_ms = 335;
    constexpr unsigned on_return_ms = 305;
    constexpr unsigned off_return_ms = 315;
    const bool opening = pulse_us < 1500;
    const unsigned return_us = opening ? 1590 : 1410;
    const unsigned return_ms = opening ? on_return_ms : off_return_ms;
    ESP_LOGI(TAG_SERVO, "%s: travel %u ticks, return %u ticks at %u us",
             opening ? "ON" : "OFF", (unsigned)pdMS_TO_TICKS(travel_ms),
             (unsigned)pdMS_TO_TICKS(return_ms), return_us);
    servo_move_us(pulse_us);
    vTaskDelay(pdMS_TO_TICKS(travel_ms));
    servo_move_us(return_us);
    vTaskDelay(pdMS_TO_TICKS(return_ms));
    servo_move_us(1500);
}
