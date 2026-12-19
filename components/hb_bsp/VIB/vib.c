/**
 * @file vib.c
 * @brief 振动马达 LEDC PWM 驱动（从 EGG 参考实现收敛到总项目）
 *
 * 与原实现的关键区别：
 *   - 每次脉冲记录截止时间；旧定时器回调若在新脉冲之后才运行，会看到
 *     新截止时间尚未到期并直接忽略，不能把新脉冲误停。
 *   - 对 LEDC/esp_timer 的返回值和停止失败做检查；所有入口由同一把锁串行化。
 */

#include "vib.h"

#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define TAG "vib"

#define VIB_LEDC_MODE LEDC_LOW_SPEED_MODE
#define VIB_LEDC_TIMER LEDC_TIMER_0
#define VIB_LEDC_CHANNEL LEDC_CHANNEL_0
#define VIB_LEDC_RES LEDC_TIMER_10_BIT
#define VIB_LEDC_FREQ_HZ 10000
#define VIB_DUTY_MAX 1023

#if VIB_GPIO_PIN == GPIO_NUM_19 && \
    (defined(CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG) || \
     defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG) || \
     defined(CONFIG_USJ_ENABLE_USB_SERIAL_JTAG))
#error "GPIO19 is the motor pin; disable USB Serial/JTAG in sdkconfig"
#endif

static SemaphoreHandle_t s_lock = NULL;
static esp_timer_handle_t s_stop_timer = NULL;
static bool s_inited = false;
static bool s_pulse_active = false;
static int64_t s_pulse_deadline_us = 0;
static uint8_t s_level = 0;
static int s_pulse_log = 0;

static esp_err_t vib_apply_locked(uint8_t percent) {
    if (percent > 100) {
        percent = 100;
    }
    const uint32_t duty = ((uint32_t)VIB_DUTY_MAX * (uint32_t)percent) / 100u;
    esp_err_t err = ledc_set_duty(VIB_LEDC_MODE, VIB_LEDC_CHANNEL, duty);
    if (err == ESP_OK) {
        err = ledc_update_duty(VIB_LEDC_MODE, VIB_LEDC_CHANNEL);
    }
    if (err == ESP_OK) {
        s_level = percent;
    }
    return err;
}

static void vib_stop_locked(void) {
    s_pulse_active = false;
    if (s_stop_timer != NULL) {
        const esp_err_t err = esp_timer_stop(s_stop_timer);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "取消停止定时器失败: %s", esp_err_to_name(err));
        }
    }
    const esp_err_t err = vib_apply_locked(0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "停止 PWM 失败: %s", esp_err_to_name(err));
    }
}

static void vib_stop_timer_cb(void *arg) {
    (void)arg;
    if (s_lock == NULL || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    /* 回调开始前若已经有新脉冲写入，截止时间在未来：这是旧回调，忽略。 */
    if (s_inited && s_pulse_active && esp_timer_get_time() >= s_pulse_deadline_us) {
        s_pulse_active = false;
        const esp_err_t err = vib_apply_locked(0);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "脉冲结束停 PWM 失败: %s", esp_err_to_name(err));
        }
    }
    xSemaphoreGive(s_lock);
}

esp_err_t vib_init(void) {
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_inited) {
        xSemaphoreGive(s_lock);
        return ESP_OK;
    }

    const ledc_timer_config_t timer_cfg = {
        .speed_mode = VIB_LEDC_MODE,
        .duty_resolution = VIB_LEDC_RES,
        .timer_num = VIB_LEDC_TIMER,
        .freq_hz = VIB_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LEDC 定时器配置失败: %s", esp_err_to_name(err));
        xSemaphoreGive(s_lock);
        return err;
    }

    const ledc_channel_config_t channel_cfg = {
        .gpio_num = VIB_GPIO_PIN,
        .speed_mode = VIB_LEDC_MODE,
        .channel = VIB_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = VIB_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    err = ledc_channel_config(&channel_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LEDC 通道配置失败: %s", esp_err_to_name(err));
        xSemaphoreGive(s_lock);
        return err;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = vib_stop_timer_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "vib_stop",
        .skip_unhandled_events = false,
    };
    err = esp_timer_create(&timer_args, &s_stop_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "创建停止定时器失败: %s", esp_err_to_name(err));
        xSemaphoreGive(s_lock);
        return err;
    }

    s_level = 0;
    s_pulse_active = false;
    s_pulse_log = 0;
    s_inited = true;
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "振动马达就绪: GPIO%d, LEDC %d Hz / 10 bit, 强度 0~100%%",
             (int)VIB_GPIO_PIN, VIB_LEDC_FREQ_HZ);
    return ESP_OK;
}

void vib_set_level(uint8_t percent) {
    if (s_lock == NULL || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    if (s_inited) {
        s_pulse_active = false;
        if (s_stop_timer != NULL) {
            (void)esp_timer_stop(s_stop_timer);
        }
        const esp_err_t err = vib_apply_locked(percent);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "设置 PWM 失败: %s", esp_err_to_name(err));
        }
    }
    xSemaphoreGive(s_lock);
}

void vib_pulse(uint8_t percent, uint32_t ms) {
    if (percent == 0) {
        vib_stop();
        return;
    }
    if (s_lock == NULL || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    if (!s_inited) {
        xSemaphoreGive(s_lock);
        return;
    }
    if (percent > 100) {
        percent = 100;
    }
    if (ms == 0) {
        ms = 1;
    }

    esp_err_t err = vib_apply_locked(percent);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "脉冲启动 PWM 失败: %s", esp_err_to_name(err));
        xSemaphoreGive(s_lock);
        return;
    }
    s_pulse_active = true;
    s_pulse_deadline_us = esp_timer_get_time() + (int64_t)ms * 1000;

    err = esp_timer_stop(s_stop_timer);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "停止旧脉冲失败: %s", esp_err_to_name(err));
    }
    err = esp_timer_start_once(s_stop_timer, (uint64_t)ms * 1000ULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "启动停止定时器失败: %s", esp_err_to_name(err));
        s_pulse_active = false;
        (void)vib_apply_locked(0);
        xSemaphoreGive(s_lock);
        return;
    }

    if (s_pulse_log < 3) {
        ESP_LOGI(TAG, "脉冲 #%d: 强度 %u%% (duty %u/%d), %u ms", s_pulse_log,
                 (unsigned)percent,
                 (unsigned)(((uint32_t)VIB_DUTY_MAX * percent) / 100u),
                 VIB_DUTY_MAX, (unsigned)ms);
        ++s_pulse_log;
    }
    xSemaphoreGive(s_lock);
}

void vib_stop(void) {
    if (s_lock == NULL || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    if (s_inited) {
        vib_stop_locked();
    }
    xSemaphoreGive(s_lock);
}

void vib_selftest(uint32_t ms) {
    vib_pulse(100, ms);
}

uint8_t vib_get_level(void) {
    if (s_lock == NULL || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return 0;
    }
    const uint8_t level = s_inited ? s_level : 0;
    xSemaphoreGive(s_lock);
    return level;
}

bool vib_is_active(void) {
    if (s_lock == NULL || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }
    const bool active = s_inited && s_level > 0;
    xSemaphoreGive(s_lock);
    return active;
}
