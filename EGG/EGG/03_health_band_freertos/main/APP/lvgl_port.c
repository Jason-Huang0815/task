/**
 ****************************************************************************************************
 * @file        lvgl_port.c
 * @brief       LVGL 移植层实现(显示 / 触摸 / 时基)
 ****************************************************************************************************
 * @attention
 *
 *  显示: 直接用 RGB 屏的双帧缓冲做 LVGL 的全屏双缓冲(full_refresh = 1),
 *        刷屏时只切换缓冲区地址, 不额外拷贝。
 *
 *  !!! 界面必须和 RGB 屏中断同一个核 !!!
 *      RGB 屏的 DMA/EOF 中断是在 esp_lcd_new_rgb_panel() 里创建的, 也就是在 app_main(核 0)。
 *      界面 flush 直接把像素写进那块 PSRAM 帧缓冲, 只有"写"和"读"同核, 才同时满足:
 *        DCache 一致 / LVGL 时基一致 / 帧缓冲切换有序。
 *      任意一条跨核, 屏幕都会撕裂或持续闪烁(详见 docs/03_FreeRTOS双核架构说明.md 8.1)。
 *      所以 APP_CORE_UI 必须是 0。下面 flush 里的 msync 与帧同步是"同核后仍保留"的兜底。
 *
 *  时基: 由 ui 任务每轮循环调用 lvgl_port_tick_update() 在本地推进,
 *        不使用 esp_timer 回调 —— 那会让 lv_tick_inc() 与 lv_timer_handler() 分处两核,
 *        而 sys_time 只是普通静态变量, 跨核 cache 不可见, LVGL 时间会时走时停。
 *
 ****************************************************************************************************
 */

#include "lvgl_port.h"

#include "esp_cache.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"

#include "lcd.h"
#include "touch.h"

#define TAG             "lvgl_port"

static int s_flush_log = 0;             /* 只打印前几次 flush 的诊断信息, 避免刷屏 */

static void lvgl_disp_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map);

/**
 * @brief   初始化 LVGL 移植层
 * @note    必须在创建 ui 任务之前调用(在 app_main 里), 之后界面对象由 ui 任务创建
 *
 *  这里故意不创建 esp_timer 的 1 ms tick: 那会让 lv_tick_inc() 跑在核 0 的 Timer 任务,
 *  而 lv_timer_handler() 跑在 ui 任务里 —— sys_time 只是普通静态变量, 两个核的 L1 DCache
 *  互不可见, 会读到旧值, LVGL 的时间时走时停, 定时器一会儿不触发、一会儿集中触发,
 *  屏幕就会持续跳。时基改由 ui 任务在本地推进(见 lvgl_port_tick_update)。
 */
void lvgl_port_init(void)
{
    lv_init();              /* 初始化LVGL图形库 */
    lv_port_disp_init();    /* lvgl显示接口初始化, 放在lv_init()的后面 */
    lv_port_indev_init();   /* lvgl输入接口初始化, 放在lv_init()的后面 */
}

/**
 * @brief   推进 LVGL 的时基(1 ms 单位)
 * @note    必须在 ui 任务里、每次循环开头调用一次。用 esp_timer 的硬件计数算差值,
 *          精度 1 µs, 不足 1 ms 的余量留到下次, 不会累积漂移。
 *          与 lv_timer_handler() 同核, 因此 sys_time 不存在跨核可见性问题。
 */
void lvgl_port_tick_update(void)
{
    static int64_t last_us = 0;

    int64_t now_us = esp_timer_get_time();

    if (last_us == 0)
    {
        last_us = now_us;
        return;
    }

    uint32_t elapsed_ms = (uint32_t)((now_us - last_us) / 1000);

    if (elapsed_ms > 0)
    {
        lv_tick_inc(elapsed_ms);
        last_us += (int64_t)elapsed_ms * 1000;      /* 只前进整毫秒, 余数下次再算 */
    }
}

/**
 * @brief       初始化并注册显示设备
 */
lv_disp_t *lv_port_disp_init(void)
{
    void *lcd_buffer[2];        /* 指向屏幕双缓存 */

    /* 初始化显示设备LCD */
    lcd_init();

    /* 使用双缓冲: 直接借用 RGB 屏的帧缓冲, 不需要额外分配 */
    if (lcddev.id <= 0x7084)    /* RGB屏触摸屏 */
    {
        ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(lcddev.lcd_panel_handle, 2,
                                                          &lcd_buffer[0], &lcd_buffer[1]));
    }

    /* 注意: lv_disp_draw_buf_init() 的第 4 个参数是"像素数", 不是字节数!
     * 原工程传的是 width*height*sizeof(lv_color_t)(字节), 于是 LVGL 认为缓冲区比屏幕大一倍,
     * lv_refr.c 里 full_sized = (size == hor_res*ver_res) 判为 false,
     * 会跳过"等待上一帧 flush 完成"的分支, 直接开始画下一帧 —— 单核时被时序掩盖, 双核下就撕裂。 */
    uint32_t draw_buffer_px = (uint32_t)lcddev.width * (uint32_t)lcddev.height;

    static lv_disp_draw_buf_t disp_buf;
    lv_disp_draw_buf_init(&disp_buf, lcd_buffer[0], lcd_buffer[1], draw_buffer_px);

    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);

    disp_drv.hor_res  = lcddev.width;
    disp_drv.ver_res  = lcddev.height;
    disp_drv.flush_cb = lvgl_disp_flush_cb;
    disp_drv.draw_buf = &disp_buf;
    disp_drv.user_data = lcddev.lcd_panel_handle;
    disp_drv.full_refresh = 1;

    return lv_disp_drv_register(&disp_drv);
}

/**
 * @brief       初始化并注册输入设备
 * @note        这里调了三个参数, 都是为了让触摸"跟手":
 *
 *              ① read_timer 周期: 默认 30 ms。也就是手指移动后最多要等 30 ms 才被采到一次,
 *                 而且手势是靠"每个采样周期的位移"累加的, 采样越稀手感越黏。
 *                 降到 10 ms(100 Hz), 与 GT9xxx 的报点率同量级。
 *              ② gesture_min_velocity: 默认 3 px。LVGL 认为"单周期位移小于这个值 = 没动",
 *                 会把已累计的手势位移清零。慢速拖动时每 10 ms 只走 2 px, 就永远攒不出手势。
 *                 降到 1 px, 慢滑也能识别。
 *              ③ gesture_limit: 默认 50 px 才判定为手势。屏幕只有 800×480, 手指正常一划
 *                 都是 200+ px, 30 px 足够区分"滑动"和"点按", 又不会划半天没反应。
 */
lv_indev_t *lv_port_indev_init(void)
{
    tp_dev.init();

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);

    indev_drv.type                 = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb              = touchpad_read;
    indev_drv.gesture_min_velocity = 1;     /* 默认 3 */
    indev_drv.gesture_limit        = 30;    /* 默认 50 */

    lv_indev_t *indev = lv_indev_drv_register(&indev_drv);

    /* read_timer 是 lv_indev_drv_register() 里创建的, 注册之后才能改周期 */
    if (indev_drv.read_timer != NULL)
    {
        lv_timer_set_period(indev_drv.read_timer, 10);      /* 默认 30 ms */
    }

    return indev;
}

/**
 * @brief        将内部缓冲区的内容刷新到显示屏上的特定区域
 * @note         本函数与 RGB 屏中断同核(都在核 0), 下面两件事严格来说已非必需,
 *               但保留作为兜底: 万一以后有人把界面挪到别的核, 不至于又踩一遍 8.1 的坑。
 *
 *               ① cache 一致性: 两个核的 DCache 独立, 刷屏前把本核刚画好的像素写回 PSRAM,
 *                  否则读帧缓冲的那一侧可能拿到上一帧的旧数据。
 *               ② 帧同步: RGB 屏在 bounce buffer 模式下, 帧缓冲的切换发生在"整帧填充完成"的
 *                  中断里(esp_lcd_panel_rgb.c: bb_fb_index = cur_fb_index)。在这之前屏幕仍在读
 *                  旧缓冲, 若此时就让 LVGL 去改写它, 画面会撕裂。
 *                  正点原子的 lcd_clear() 里也是同样的做法: 刷完先等 refresh_done_flag 才切缓冲。
 */
static void lvgl_disp_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map)
{
    esp_lcd_panel_handle_t panel_handle = (esp_lcd_panel_handle_t)drv->user_data;
    esp_err_t              err = ESP_OK;

    /* ---- ① 跨核 cache 写回: full_refresh = 1 时 color_map 就是某个 RGB 帧缓冲的首地址 ---- */
    if (esp_ptr_external_ram(color_map))
    {
        size_t bytes = (size_t)lcddev.width * (size_t)lcddev.height * sizeof(lv_color_t);

        bytes = (bytes + 63u) & ~(size_t)63u;       /* esp_cache_msync 要求按 cache line 对齐 */

        /* flags = 0 表示只写回(clean), 不失效: 下一帧还要接着写这块内存, 保留 cache 更快 */
        err = esp_cache_msync(color_map, bytes, 0);
    }

    /* ---- 提交给 RGB 外设: 这一步只是把 cur_fb_index 指向这块缓冲 ---- */
    esp_lcd_panel_draw_bitmap(panel_handle, area->x1, area->y1, area->x2 + 1, area->y2 + 1, color_map);

    /* ---- ② 等这一帧真正播完, 再放行 LVGL ---- */
    int64_t  t0      = esp_timer_get_time();
    bool     ok      = lcd_wait_frame_done(80);
    uint32_t wait_us = (uint32_t)(esp_timer_get_time() - t0);

    /* 帧结束标志是在"最后一个 bounce buffer 填完"时置位的, 此时屏幕还在播最后约 10 行(≈0.5 ms),
       再让出 1 ms 保证屏幕确实开始播刚提交的这一帧, 之后 LVGL 才能安全改写另一块 */
    vTaskDelay(1);

    if (s_flush_log < 20)
    {
        ESP_LOGI(TAG, "flush#%d map=%p msync=%s wait=%u.%02ums ok=%d",
                 s_flush_log, color_map, esp_err_to_name(err),
                 (unsigned)(wait_us / 1000u), (unsigned)((wait_us % 1000u) / 10u), (int)ok);
        s_flush_log++;
    }

    /* 重要!!! 通知图形库，已经刷新完毕了 */
    lv_disp_flush_ready(drv);
}


/**
 * @brief       获取触摸屏设备的状态
 */
static bool touchpad_is_pressed(void)
{
    tp_dev.scan(0);

    return ((tp_dev.sta & TP_PRES_DOWN) != 0);
}

/**
 * @brief       在触摸屏被按下的时候读取 x、y 坐标
 */
static void touchpad_get_xy(lv_coord_t *x, lv_coord_t *y)
{
    (*x) = tp_dev.x[0];
    (*y) = tp_dev.y[0];
}

/**
 * @brief       图形库的触摸屏读取回调函数
 */
void touchpad_read(lv_indev_drv_t *indev_drv, lv_indev_data_t *data)
{
    static lv_coord_t last_x = 0;
    static lv_coord_t last_y = 0;

    (void)indev_drv;

    if (touchpad_is_pressed())
    {
        touchpad_get_xy(&last_x, &last_y);
        data->state = LV_INDEV_STATE_PR;
    }
    else
    {
        data->state = LV_INDEV_STATE_REL;
    }

    data->point.x = last_x;
    data->point.y = last_y;
}
