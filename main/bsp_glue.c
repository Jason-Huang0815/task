/**
 * @file  bsp_glue.c
 * @brief 正点原子 BSP 的 C 语言隔离层。
 *
 * 为什么单独一个 .c：BSP 的头文件是给 C 用的，在 C++ 里直接 include 会因为
 * 链接属性（extern "C"）冲突编译不过。这里用 C 把它们包成 4 个函数，
 * C++ 侧（ui_port.cpp）只看到这 4 个接口，两边都不受影响。
 */

#include <stdint.h>

#include "esp_lcd_types.h"
#include "esp_err.h"

#include "lcd.h"
#include "rgblcd.h"
#include "touch.h"
#include "xl9555.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

/* lcd.c 里实现了但 lcd.h 没声明 */
extern uint16_t lcd_panelid_read(void);

/* IO 扩展 → 面板 ID → RGB 面板 → 背光 */
esp_lcd_panel_handle_t hb_bsp_display_init(void)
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