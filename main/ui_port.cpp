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
 *   3. lv_display_create()   —— 注册 RGB565 显示设备与双缓冲换帧回调
 *   4. hb_bsp_touch_init() + 自建 indev —— 注册触摸输入设备
 *   5. UiBridge::begin()      —— 建状态栏、六个页面与弹窗
 *   6. 常驻任务里调 UiBridge::tick() 刷新模型
 */

#include <atomic>
#include <cstdint>

#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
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
}

/* 传感器自检与 50 Hz 采样（bringup_i2c.cpp / imu_sample.cpp） */
extern "C" void hb_bringup_i2c_mpu(void);
extern "C" void hb_start_imu_sampling(void);
extern "C" uint32_t hb_imu_steps(void);

namespace {

constexpr const char* kTag = "ui_port";

constexpr uint32_t kHres = 800;
constexpr uint32_t kVres = 480;
constexpr TickType_t kFrameTimeout = pdMS_TO_TICKS(100);
StaticSemaphore_t g_frame_done_storage;
SemaphoreHandle_t g_frame_done = nullptr;
std::atomic<uint32_t> g_flush_count{0};
std::atomic<uint32_t> g_vsync_count{0};
std::atomic<uint32_t> g_bounce_frame_count{0};
std::atomic<uint32_t> g_frame_timeout_count{0};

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

bool IRAM_ATTR on_bounce_frame_done(esp_lcd_panel_handle_t,
                                    const esp_lcd_rgb_panel_event_data_t*, void*) {
    g_bounce_frame_count.fetch_add(1, std::memory_order_relaxed);
    BaseType_t taskWoken = pdFALSE;
    xSemaphoreGiveFromISR(g_frame_done, &taskWoken);
    return taskWoken == pdTRUE;
}

bool IRAM_ATTR on_panel_vsync(esp_lcd_panel_handle_t,
                              const esp_lcd_rgb_panel_event_data_t*, void*) {
    g_vsync_count.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void lvgl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    auto* panel = static_cast<esp_lcd_panel_handle_t>(lv_display_get_user_data(disp));
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1,
                                             area->y2 + 1, px_map));

    // 提交后清掉旧通知。收到下一次通知时，驱动已切换到新提交的帧。
    xSemaphoreTake(g_frame_done, 0);
    while (xSemaphoreTake(g_frame_done, kFrameTimeout) != pdTRUE) {
        g_frame_timeout_count.fetch_add(1, std::memory_order_relaxed);
        ESP_LOGW(kTag, "等待 RGB 换帧超时，请求下一个 VSYNC 恢复传输");
        ESP_ERROR_CHECK(esp_lcd_rgb_panel_restart(panel));
    }
    g_flush_count.fetch_add(1, std::memory_order_relaxed);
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

    g_frame_done = xSemaphoreCreateBinaryStatic(&g_frame_done_storage);
    esp_lcd_rgb_panel_event_callbacks_t callbacks{};
    callbacks.on_bounce_frame_finish = on_bounce_frame_done;
    callbacks.on_vsync = on_panel_vsync;
    const esp_err_t callback_err = esp_lcd_rgb_panel_register_event_callbacks(panel, &callbacks, nullptr);
    if (callback_err != ESP_OK) {
        ESP_LOGE(kTag, "注册 RGB 换帧回调失败: %s", esp_err_to_name(callback_err));
        return false;
    }

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = 8192;
    port_cfg.task_max_sleep_ms = 500;
    // 绘制和 RGB 中断放在同一核心，避免两核同时访问 PSRAM 帧缓冲。
    port_cfg.task_affinity = xPortGetCoreID();
    const esp_err_t port_err = lvgl_port_init(&port_cfg);
    if (port_err != ESP_OK) {
        ESP_LOGE(kTag, "lvgl_port_init 失败: %s", esp_err_to_name(port_err));
        return false;
    }

    if (!lvgl_port_lock(0)) {
        return false;
    }
    lv_display_t* disp = lv_display_create(static_cast<int32_t>(panel_w), static_cast<int32_t>(panel_h));
    if (disp == nullptr) {
        lvgl_port_unlock();
        ESP_LOGE(kTag, "创建 LVGL 显示设备失败");
        return false;
    }
    lv_display_set_user_data(disp, panel);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);
    // 屏幕上电从 fb0 读，LVGL 首帧画到空闲的 fb1。
    lv_display_set_buffers(disp, fb1, fb0, panel_w * panel_h * sizeof(uint16_t),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lvgl_port_unlock();

    ESP_LOGI(kTag, "显示设备就绪 %ux%u (RGB565 双缓冲同步换帧)", (unsigned)panel_w,
             (unsigned)panel_h);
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
    uint32_t last_vsync = 0;
    uint32_t last_bounce = 0;
    uint32_t last_timeout = 0;
    while (true) {
        const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        bridge.tick(now_ms, hb_imu_steps(), /*stepsAreDaily=*/false);
        app.tick();

        /* 每 2 秒记录界面提交、面板扫描和供数完成的帧数。 */
        if (now_ms - last_report >= 2000u) {
            const uint32_t cur = g_flush_count.load(std::memory_order_relaxed);
            const uint32_t vsync = g_vsync_count.load(std::memory_order_relaxed);
            const uint32_t bounce = g_bounce_frame_count.load(std::memory_order_relaxed);
            const uint32_t timeout = g_frame_timeout_count.load(std::memory_order_relaxed);
            ESP_LOGI(kTag, "RGB 2 秒: 提交 %u, VSYNC %u, 供数完成 %u, 换帧超时 %u",
                     (unsigned)(cur - last_count), (unsigned)(vsync - last_vsync),
                     (unsigned)(bounce - last_bounce), (unsigned)(timeout - last_timeout));
            last_count = cur;
            last_vsync = vsync;
            last_bounce = bounce;
            last_timeout = timeout;
            last_report = now_ms;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
