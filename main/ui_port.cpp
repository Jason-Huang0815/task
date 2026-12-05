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

constexpr TickType_t kFrameTimeout = pdMS_TO_TICKS(100);
StaticSemaphore_t g_frame_done_storage;
SemaphoreHandle_t g_frame_done = nullptr;
std::atomic<uint32_t> g_flush_count{0};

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
                                  const esp_lcd_rgb_panel_event_data_t*, void* context) {
    // 注册发生在面板启动后。驱动先设置回调，再设置 context。
    if (context == nullptr) {
        return false;
    }
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(context), &wake);
    return wake == pdTRUE;
}

void lvgl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    auto* panel = static_cast<esp_lcd_panel_handle_t>(lv_display_get_user_data(disp));
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1,
                                             area->y2 + 1, px_map));

    // 提交后清掉旧通知。下一次通知到来时，驱动已读完旧帧并选中本次提交的帧。
    xSemaphoreTake(g_frame_done, 0);
    while (xSemaphoreTake(g_frame_done, kFrameTimeout) != pdTRUE) {
        ESP_LOGW(kTag, "等待 RGB 帧切换超时，请求在下一个 VSYNC 恢复传输");
        ESP_ERROR_CHECK(esp_lcd_rgb_panel_restart(panel));
    }
    g_flush_count.fetch_add(1, std::memory_order_relaxed);
    lv_display_flush_ready(disp);
}

bool bringup_display() {
    uint32_t width = 0;
    uint32_t height = 0;
    esp_lcd_panel_handle_t panel = hb_bsp_display_init(&width, &height);
    if (panel == nullptr) {
        ESP_LOGE(kTag, "RGB 面板创建失败");
        return false;
    }
    ESP_LOGI(kTag, "面板 ID: 0x%04X", (unsigned)hb_bsp_lcd_id());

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
    const esp_err_t callback_err =
        esp_lcd_rgb_panel_register_event_callbacks(panel, &callbacks, g_frame_done);
    if (callback_err != ESP_OK) {
        ESP_LOGE(kTag, "注册 RGB 换帧回调失败: %s", esp_err_to_name(callback_err));
        return false;
    }

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = 8192;
    // 与面板中断同核，避免另一核在清除旧通知后才送达该通知。
    port_cfg.task_affinity = xPortGetCoreID();
    const esp_err_t port_err = lvgl_port_init(&port_cfg);
    if (port_err != ESP_OK) {
        ESP_LOGE(kTag, "lvgl_port_init 失败: %s", esp_err_to_name(port_err));
        return false;
    }

    if (!lvgl_port_lock(0)) {
        return false;
    }
    lv_display_t* disp = lv_display_create(width, height);
    if (disp == nullptr) {
        lvgl_port_unlock();
        ESP_LOGE(kTag, "创建 LVGL 显示设备失败");
        return false;
    }
    lv_display_set_user_data(disp, panel);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);
    // 驱动上电读取 fb0。LVGL 的首帧画在 fb1，之后双方交替使用两块缓冲区。
    lv_display_set_buffers(disp, fb1, fb0, width * height * sizeof(uint16_t),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lvgl_port_unlock();

    ESP_LOGI(kTag, "显示设备就绪 %ux%u (RGB565 双缓冲，等待换帧)", (unsigned)width,
             (unsigned)height);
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
    while (true) {
        const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        bridge.tick(now_ms, hb_imu_steps());
        app.tick();

        /* 临时：每 2 秒报一次真实刷屏频率 */
        if (now_ms - last_report >= 2000u) {
            const uint32_t cur = g_flush_count.load(std::memory_order_relaxed);
            const uint32_t hz = (cur - last_count) / 2u;
            ESP_LOGI(kTag, "刷屏频率约 %u 次/秒", (unsigned)hz);
            last_count = cur;
            last_report = now_ms;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
