/**
 * @file  ui_port.cpp
 * @brief 屏幕与界面的装配层。
 *
 * 职责：把「正点原子 BSP（RGB 屏 / 触摸 / IO 扩展）」（经 bsp_glue.c 隔离）
 * 和「hb_ui + hb_app 界面框架」接起来，对外只暴露一个 hb_ui_start()。
 *
 * 装配顺序（对应第 10 课：lv_init / disp / indev / tick / handler）：
 *   1. hb_bsp_display_init()  —— XL9555 + 读面板 ID + 创建 RGB 面板 + 开背光
 *   2. lvgl_port_init()       —— 建 LVGL 任务与 5 ms 时基（等于课件的 tick + handler）
 *   3. lvgl_port_add_disp_rgb() —— 注册显示设备（flush 由 esp_lvgl_port 负责）
 *   4. hb_bsp_touch_init() + 自建 indev —— 注册触摸输入设备
 *   5. UiBridge::begin()      —— 建状态栏、六个页面与弹窗
 *   6. 常驻任务里调 UiBridge::tick() 刷新模型
 */

#include <cstdint>
#include <cstring>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_types.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"

#include "app/app_controller.h"
#include "app/ui_bridge.h"
#include "common/settings.h"
#include "service/event_bus.h"

/* bsp_glue.c 提供的 C 接口 */
extern "C" {
esp_lcd_panel_handle_t hb_bsp_display_init(uint32_t* width, uint32_t* height);
uint32_t hb_bsp_lcd_id(void);
esp_err_t hb_bsp_touch_init(void);
int hb_bsp_touch_scan(uint16_t* x, uint16_t* y);
void hb_bsp_backlight(int on);
void hb_bsp_i2c_scan(void);
void hb_bsp_paint_bars(void* panel_handle);
}

/* 传感器自检与 50 Hz 采样（bringup_i2c.cpp / imu_sample.cpp） */
extern "C" void hb_bringup_i2c_mpu(void);
extern "C" void hb_start_imu_sampling(void);
/* 计步器累计步数：imu_sample.cpp 里 50 Hz 任务算好后放在这里，
   UiBridge 每次 tick 取一次。不传这个值，界面上的步数会一直停在 0。 */
extern "C" uint32_t hb_imu_steps(void);

/* 温度传感器 TMP117 的采样任务（temp_sample.cpp） */
extern "C" void hb_start_temp_sampling(void);
extern "C" int32_t hb_temp_x100(void);
extern "C" bool hb_temp_valid(void);

namespace {

constexpr const char* kTag = "ui_port";

constexpr uint32_t kHres = 800;
constexpr uint32_t kVres = 480;
/* 面板是 16 位 RGB565：每像素 2 字节。
 * 别用 sizeof(lv_color_t)：LVGL 9 的 lv_color_t 是 RGB888（3 字节），
 * 拿它算缓冲/拷贝长度，会给 768 KB 的帧缓冲多写 384 KB，直接踩内存。 */
constexpr uint32_t kBytesPerPixel = 2;
/* 分带渲染：每次刷 40 行，写 PSRAM 的量小，屏幕 DMA 不会被拖慢 */
constexpr uint32_t kLinesPerChunk = 40;

/* 触摸：把 BSP 的扫描结果转成 LVGL 的按下/松开事件 */
void touch_read_cb(lv_indev_t* indev, lv_indev_data_t* data) {
    (void)indev;

    uint16_t x = 0;
    uint16_t y = 0;
    if (hb_bsp_touch_scan(&x, &y) != 0) {
        data->point.x = static_cast<lv_coord_t>(x);
        data->point.y = static_cast<lv_coord_t>(y);
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

/* 方案 A：画展分家。
 * LVGL 永远只画 fb0（单绘制缓冲），flush 里把 fb0 整块抄到 fb1，
 * DMA 永远只展 fb1。装修队和快递员各用各的画布，从根上消除换岗打架
 * （docs/display-issue.md 里方案 1~11 全失败后的新尝试，待真机验证）。 */
uint32_t g_flush_count = 0;  /* 临时统计：每秒刷了多少次 */

/* 展板：bringup_display() 里从面板双帧缓冲中取到的第二块 */
void* g_display_fb = nullptr;

void lvgl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    (void)area;
    auto* panel = static_cast<esp_lcd_panel_handle_t>(lv_display_get_user_data(disp));

    /* 画布 → 展板整块拷贝（RGB565：800×480×2 = 768 KB，PSRAM 内部，毫秒级） */
    memcpy(g_display_fb, px_map,
           static_cast<size_t>(kHres) * kVres * kBytesPerPixel);
    /* 快递员永远只从展板搬 */
    esp_lcd_panel_draw_bitmap(panel, 0, 0, static_cast<int>(kHres), static_cast<int>(kVres),
                              g_display_fb);
    ++g_flush_count;
    lv_display_flush_ready(disp);
}

bool bringup_display() {
    uint32_t panel_w = 0;
    uint32_t panel_h = 0;
    esp_lcd_panel_handle_t panel = hb_bsp_display_init(&panel_w, &panel_h);
    if (panel == nullptr) {
        ESP_LOGE(kTag, "RGB 面板创建失败");
        return false;
    }
    ESP_LOGI(kTag, "面板 ID: 0x%04X, %ux%u", (unsigned)hb_bsp_lcd_id(),
             (unsigned)panel_w, (unsigned)panel_h);
    if (panel_w != kHres || panel_h != kVres) {
        ESP_LOGW(kTag, "面板分辨率 %ux%u 与界面按 %ux%u 布局不符，坐标和布局会错位",
                 (unsigned)panel_w, (unsigned)panel_h, (unsigned)kHres, (unsigned)kVres);
    }

    void* fb0 = nullptr;
    void* fb1 = nullptr;
    const esp_err_t fb_err = esp_lcd_rgb_panel_get_frame_buffer(panel, 2, &fb0, &fb1);
    if (fb_err != ESP_OK || fb0 == nullptr || fb1 == nullptr) {
        ESP_LOGE(kTag, "取帧缓冲失败: %s", esp_err_to_name(fb_err));
        return false;
    }

    /* 方案 A：fb0 给 LVGL 当画布，fb1 做展板（DMA 只从 fb1 搬） */
    g_display_fb = fb1;

    const lvgl_port_cfg_t port_cfg = {
        .task_priority = 4,
        .task_stack = 8192,
        .task_affinity = -1,
        .task_max_sleep_ms = 500,
        .timer_period_ms = 5,
    };
    const esp_err_t port_err = lvgl_port_init(&port_cfg);
    if (port_err != ESP_OK) {
        ESP_LOGE(kTag, "lvgl_port_init 失败: %s", esp_err_to_name(port_err));
        return false;
    }

    if (!lvgl_port_lock(0)) {
        return false;
    }
    lv_display_t* disp =
        lv_display_create(static_cast<int32_t>(kHres), static_cast<int32_t>(kVres));
    lv_display_set_user_data(disp, panel);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);
    lv_display_set_buffers(disp, fb0, nullptr,
                           static_cast<uint32_t>(kHres * kVres * kBytesPerPixel),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lvgl_port_unlock();

    ESP_LOGI(kTag, "显示设备就绪 %ux%u (方案A画展分家: 画 fb0=%p 展 fb1=%p)", (unsigned)kHres,
             (unsigned)kVres, fb0, fb1);
    return true;
}

bool bringup_touch() {
    if (hb_bsp_touch_init() != ESP_OK) {
        ESP_LOGE(kTag, "触摸初始化失败");
        return false;
    }

    if (!lvgl_port_lock(0)) {
        return false;
    }
    lv_indev_t* indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);
    lvgl_port_unlock();

    ESP_LOGI(kTag, "触摸设备就绪");
    return true;
}

}  // namespace

extern "C" void hb_ui_start(void) {
    /* 业务层：事件总线 + 控制器（计步 / 久坐服务都在里面） */
    static hb::EventBus bus;
    static hb::AppController app(bus);
    if (!app.begin()) {
        ESP_LOGE(kTag, "AppController 初始化失败");
    }

    if (!bringup_display()) {
        return;
    }
    if (!bringup_touch()) {
        ESP_LOGW(kTag, "触摸不可用，界面仍会显示但无法操作");
    }

    hb_bsp_i2c_scan();

    /* 传感器：复用触摸那条总线（38/39），自检后开 50 Hz 采样任务 */
    hb_bringup_i2c_mpu();
    hb_start_imu_sampling();

    /* 温度传感器挂同一条总线：1 Hz 出数，经 UiBridge 送到表盘与体温页 */
    hb_start_temp_sampling();

    /* 装配界面 */
    static app::UiBridge bridge(bus, app.stepService(), app.sedentaryService(), app.settings());

    ui::Port port;
    port.lock = []() { lvgl_port_lock(0); };
    port.unlock = []() { lvgl_port_unlock(); };

    ui::BacklightPort backlight;
    backlight.setPct = [](int pct) { hb_bsp_backlight(pct > 0 ? 1 : 0); };

    if (!lvgl_port_lock(0)) {
        return;
    }
    lv_obj_t* host = lv_screen_active();
    const bool ok = bridge.begin(host, port, backlight);
    lvgl_port_unlock();

    if (!ok) {
        ESP_LOGE(kTag, "界面装配失败");
        return;
    }
    ESP_LOGI(kTag, "界面已启动");

    /* 刷新任务：UiBridge::tick 内部已按 port 加锁，这里不能再套锁 */
    uint32_t last_report = 0;
    uint32_t last_count = 0;
    while (true) {
        const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
/* 步数与体温都由采样任务放在原子量里，这里每 20 ms 取一次注入界面：
           步数从 imu_sample.cpp 取，体温从 temp_sample.cpp 取。 */
        bridge.tick(now_ms, hb_imu_steps(), hb_temp_x100(), hb_temp_valid());
        app.tick();

        /* 临时：每 2 秒报一次真实刷屏频率 */
        if (now_ms - last_report >= 2000u) {
            const uint32_t cur = g_flush_count;
            const uint32_t hz = (cur - last_count) / 2u;
            ESP_LOGI(kTag, "刷屏频率约 %u 次/秒", (unsigned)hz);
            last_count = cur;
            last_report = now_ms;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}