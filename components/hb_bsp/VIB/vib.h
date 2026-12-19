#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 当前实物沿用 EGG 的马达接线：GPIO19 经三极管/MOS 驱动。
 * 本项目 RGB 屏把 GPIO5 用作 PCLK，旧的 GPIO5 文档参数不可再用。
 * GPIO19 是 USB D-：使用它时必须关闭 USB Serial/JTAG 控制台和模块，
 * 否则 USB PHY 会和马达争用这个引脚。vib.c 对此有编译期检查。
 */
#define VIB_GPIO_PIN GPIO_NUM_19

/// LEDC 低速模式 10 kHz / 10 bit，初始化后占空比为 0。
esp_err_t vib_init(void);

/// 持续输出指定强度(0–100%)，不自动停止；再次调用会取消未完成的脉冲。
void vib_set_level(uint8_t percent);

/// 按强度短振 ms 毫秒后自动停。重复调用会用新的强度/时长覆盖旧脉冲。
void vib_pulse(uint8_t percent, uint32_t ms);

/// 立即停振，并取消尚未到期的脉冲。
void vib_stop(void);

/// 上电自检：全速振动 ms 毫秒，用于区分软件与接线问题。
void vib_selftest(uint32_t ms);

/// 当前是否正在输出。
uint8_t vib_get_level(void);
bool vib_is_active(void);

#ifdef __cplusplus
}
#endif
