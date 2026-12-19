/**
 ****************************************************************************************************
 * @file        vib.c
 * @brief       振动马达驱动实现(LEDC 硬件 PWM + esp_timer 定时停止)
 ****************************************************************************************************
 * @attention
 *
 *  强度映射:
 *      占空比 = 1023 × percent / 100      (10 bit 分辨率, 100 档够细)
 *      马达不是线性器件, 低占空比(~15% 以下)通常转不起来, 属于正常现象;
 *      要更"线性"的手感可以在 vib_apply() 里加一段软件补偿曲线。
 *
 *  停止策略:
 *      用 esp_timer 单次定时器而不是 vTaskDelay —— vib_pulse() 在界面任务里被调用,
 *      阻塞式延时会让 LVGL 整整停摆 ms 毫秒, 拖动滑块会明显卡顿。
 *      esp_timer 回调里只改一次占空比, 纳秒级开销。
 *
 ****************************************************************************************************
 */

#include "vib.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "driver/ledc.h"

#define TAG     "vib"

/*==============================================================================
 *  LEDC 配置
 *============================================================================*/
#define VIB_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define VIB_LEDC_TIMER      LEDC_TIMER_0
#define VIB_LEDC_CHANNEL    LEDC_CHANNEL_0
#define VIB_LEDC_RES        LEDC_TIMER_10_BIT
#define VIB_LEDC_FREQ_HZ    10000               /* 10 kHz: 高于人耳敏感的 2~5 kHz, 听不到啸叫 */
#define VIB_DUTY_MAX        1023                /* 10 bit 满量程 */

/*==============================================================================
 *  内部变量
 *============================================================================*/
static esp_timer_handle_t s_stop_timer = NULL;
static volatile uint8_t   s_level = 0;          /* 当前强度(0~100) */
static bool               s_inited = false;
static int                s_pulse_log = 0;      /* 只打印前几次脉冲, 避免拖动时刷屏 */

/*==============================================================================
 *  内部函数
 *============================================================================*/

/**
 * @brief   把 0~100 的强度换算成占空比并写入 LEDC
 * @param   percent : 0~100, 越界自动截断
 */
static void vib_apply(uint8_t percent)
{
    if (percent > 100)
    {
        percent = 100;
    }

    uint32_t duty = ((uint32_t)VIB_DUTY_MAX * (uint32_t)percent) / 100u;

    ledc_set_duty(VIB_LEDC_MODE, VIB_LEDC_CHANNEL, duty);
    ledc_update_duty(VIB_LEDC_MODE, VIB_LEDC_CHANNEL);

    s_level = percent;
}

/**
 * @brief   脉冲结束回调: 把占空比拉回 0
 * @note    运行在 esp_timer 任务里, 与调用 vib_pulse() 的任务不同,
 *          但 LEDC 驱动内部有锁, 单次写入是安全的。
 */
static void vib_stop_timer_cb(void *arg)
{
    (void)arg;

    vib_apply(0);
}

/*==============================================================================
 *  对外接口
 *============================================================================*/

esp_err_t vib_init(void)
{
    if (s_inited)
    {
        return ESP_OK;
    }

    /* 1. LEDC 定时器: 10 kHz / 10 bit */
    ledc_timer_config_t timer_cfg =
    {
        .speed_mode      = VIB_LEDC_MODE,
        .timer_num       = VIB_LEDC_TIMER,
        .duty_resolution = VIB_LEDC_RES,
        .freq_hz         = VIB_LEDC_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_cfg), TAG, "LEDC 定时器配置失败");

    /* 2. LEDC 通道: 绑到 VIB_GPIO_PIN, 初始占空比 0 */
    ledc_channel_config_t ch_cfg =
    {
        .gpio_num   = VIB_GPIO_PIN,
        .speed_mode = VIB_LEDC_MODE,
        .channel    = VIB_LEDC_CHANNEL,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = VIB_LEDC_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ch_cfg), TAG, "LEDC 通道配置失败");

    /* 3. 脉冲停止定时器(单次) */
    const esp_timer_create_args_t timer_args =
    {
        .callback = vib_stop_timer_cb,
        .arg      = NULL,
        .name     = "vib_stop",
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer_args, &s_stop_timer), TAG, "创建停止定时器失败");

    s_inited = true;

    ESP_LOGI(TAG, "振动马达就绪: GPIO%d, LEDC %d Hz / 10 bit, 强度 0~100%%",
             (int)VIB_GPIO_PIN, VIB_LEDC_FREQ_HZ);

    return ESP_OK;
}

void vib_set_level(uint8_t percent)
{
    if (!s_inited)
    {
        return;
    }

    vib_apply(percent);
}

void vib_pulse(uint8_t percent, uint32_t ms)
{
    if (!s_inited)
    {
        return;
    }

    if (percent == 0)
    {
        vib_stop();
        return;
    }

    if (ms == 0)
    {
        ms = 1;
    }

    vib_apply(percent);

    /* 前几次调用打一行日志: 现场调试时一眼就能确认"软件到底有没有驱动到" */
    if (s_pulse_log < 3)
    {
        ESP_LOGI(TAG, "脉冲 #%d: 强度 %u%% (duty %u/%d), %u ms",
                 s_pulse_log, (unsigned)percent,
                 (unsigned)(((uint32_t)VIB_DUTY_MAX * percent) / 100u), VIB_DUTY_MAX,
                 (unsigned)ms);
        s_pulse_log++;
    }

    if (s_stop_timer != NULL)
    {
        esp_timer_stop(s_stop_timer);                   /* 上一次还没到点就覆盖掉 */
        esp_timer_start_once(s_stop_timer, (uint64_t)ms * 1000ULL);
    }
}

void vib_selftest(uint32_t ms)
{
    if (!s_inited)
    {
        ESP_LOGW(TAG, "自检失败: 驱动未初始化");
        return;
    }

    ESP_LOGI(TAG, "自检: 全速振动 %u ms —— 不振就是接线问题", (unsigned)ms);

    vib_pulse(100, ms);
}

void vib_stop(void)
{
    if (!s_inited)
    {
        return;
    }

    if (s_stop_timer != NULL)
    {
        esp_timer_stop(s_stop_timer);
    }

    vib_apply(0);
}

uint8_t vib_get_level(void)
{
    return s_level;
}
