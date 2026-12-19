/**
 * @file  bsp_glue.c
 * @brief 正点原子 BSP 的 C 语言隔离层。
 *
 * 为什么单独一个 .c：BSP 的头文件是给 C 用的，在 C++ 里直接 include 会因为
 * 链接属性（extern "C"）冲突编译不过。这里用 C 封装 C++ 侧使用的接口。
 */

#include <stdint.h>

#include "esp_lcd_types.h"
#include "esp_err.h"

#include "lcd.h"
#include "rgblcd.h"
#include "touch.h"
#include "vib.h"
#include "xl9555.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_rgb.h"

/* 两条总线的句柄：myiic.c 的 I2C0(41/42)，gt9xxx.c 的 I2C1(38/39) */
extern i2c_master_bus_handle_t bus_handle;
extern i2c_master_bus_handle_t myiic1_bus_handle;

/* lcd.c 里实现了但 lcd.h 没声明 */
extern uint16_t lcd_panelid_read(void);

/* 临时诊断：不经过 LVGL，直接往帧缓冲写一次彩条 */
void hb_bsp_paint_bars(void *panel_handle)
{
    void *fb0 = NULL;
    void *fb1 = NULL;
    const esp_err_t err = esp_lcd_rgb_panel_get_frame_buffer(
        (esp_lcd_panel_handle_t)panel_handle, 2, &fb0, &fb1);
    if (err != ESP_OK || fb0 == NULL) {
        ESP_LOGE("bars", "取帧缓冲失败: %s", esp_err_to_name(err));
        return;
    }

    const int w = 800;
    const int h = 480;
    uint16_t *p = (uint16_t *)fb0;
    static const uint16_t colors[8] = {
        0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF, 0xFFFF, 0x0000,
    };
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            p[y * w + x] = colors[(x * 8) / w];
        }
    }
    ESP_LOGI("bars", "彩条已写入 fb0=%p fb1=%p", fb0, fb1);
}

/* 把触摸所在的那条总线交给传感器驱动复用（引脚 38/39，SDA=39 SCL=38） */
void *hb_bsp_i2c1_bus(void)
{
    return (void *)myiic1_bus_handle;
}

/* 临时：扫描两条 I2C 总线，确认 MPU6050 挂在哪个地址上 */
void hb_bsp_i2c_scan(void)
{
    i2c_master_bus_handle_t buses[2] = {bus_handle, myiic1_bus_handle};
    const char *names[2] = {"I2C0 pin41/42", "I2C1 pin38/39"};
    for (int k = 0; k < 2; k++) {
        if (buses[k] == NULL) {
            ESP_LOGI("scan", "%s: 未初始化", names[k]);
            continue;
        }
        ESP_LOGI("scan", "---- %s ----", names[k]);
        for (int addr = 0x08; addr < 0x78; addr++) {
            if (i2c_master_probe(buses[k], addr, 30) == ESP_OK) {
                ESP_LOGI("scan", "   应答设备 0x%02X", addr);
            }
        }
    }
}

/* IO 扩展 → 面板 ID → RGB 面板 → 背光 */
esp_lcd_panel_handle_t hb_bsp_display_init(uint32_t *width, uint32_t *height)
{
    xl9555_init();              /* 顺带完成 I2C0(41/42) 初始化 */
    LCD_BL(0);                  /* 先关背光，避免上电花屏 */

    lcddev.id = lcd_panelid_read();    /* 注意：该函数只返回 ID，不会写进 lcddev */
    ESP_LOGI("bsp", "面板 ID = 0x%04X", (unsigned)lcddev.id);
    ESP_LOGI("bsp", "PSRAM 空闲 %u 字节，最大连续块 %u 字节；内部空闲 %u 字节",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    esp_lcd_panel_handle_t panel = rgblcd_init();
    if (panel != NULL) {
        *width = rgbdev.pwidth;
        *height = rgbdev.pheight;
        LCD_BL(1);              /* 面板就绪后再开背光 */
    }
    return panel;
}

uint32_t hb_bsp_lcd_id(void)
{
    return (uint32_t)lcddev.id;
}

esp_err_t hb_bsp_touch_init(void)
{
    return tp_init();
}

/* 扫描一次触摸，返回 1 表示按下 */
int hb_bsp_touch_scan(uint16_t *x, uint16_t *y)
{
    if (tp_dev.scan != NULL) {
        tp_dev.scan(0);
    }
    if ((tp_dev.sta & TP_PRES_DOWN) != 0) {
        if (x != NULL) {
            *x = tp_dev.x[0];
        }
        if (y != NULL) {
            *y = tp_dev.y[0];
        }
        return 1;
    }
    return 0;
}

void hb_bsp_backlight(int on)
{
    LCD_BL(on ? 1 : 0);
}

/* ---- 振动马达：EGG 能力已收进总项目的 hb_bsp/VIB，不再依赖 EGG ---- */
esp_err_t hb_bsp_motor_init(void)
{
    return vib_init();
}

void hb_bsp_motor_pulse(uint8_t percent, uint32_t ms)
{
    vib_pulse(percent, ms);
}

void hb_bsp_motor_stop(void)
{
    vib_stop();
}

bool hb_bsp_motor_is_active(void)
{
    return vib_is_active();
}
