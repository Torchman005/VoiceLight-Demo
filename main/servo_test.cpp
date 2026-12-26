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
    // Apply the switch direction briefly, then counter-rotate to the
    // approximate home position and send neutral. Trial: 200 ms * 65/45,
    // return: 180 ms * 65/45 * 100/90 for a smaller reverse offset.
    servo_move_us(pulse_us);
    vTaskDelay(pdMS_TO_TICKS(290));
    const unsigned return_us = pulse_us < 1500 ? 1590 : 1410;
    ESP_LOGI(TAG_SERVO, "Returning toward home with %u us", return_us);
    servo_move_us(return_us);
    vTaskDelay(pdMS_TO_TICKS(290));
    servo_move_us(1500);
}

