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
 *   3. lv_display_create()   —— 注册 RGB565 双缓冲显示设备 + 换帧握手回调
 *      （换帧握手是画面上下抖动的解药，详见 docs/display-issue.md；
 *        这版代码来自 2cfa80a，曾被 c1be1d9 的合并误覆盖，现已恢复）
 *   4. hb_bsp_touch_init() + 自建 indev —— 注册触摸输入设备
 *   5. UiBridge::begin()      —— 建状态栏、六个页面与弹窗
 *   6. 常驻任务里调 UiBridge::tick() 刷新模型
 */

#include <atomic>
#include <ctime>
#include <cstdint>
#include <cstring>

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
#include "service/haptic_service.h"

/* bsp_glue.c 提供的 C 接口 */
extern "C" {
esp_lcd_panel_handle_t hb_bsp_display_init(uint32_t* width, uint32_t* height);
uint32_t hb_bsp_lcd_id(void);
esp_err_t hb_bsp_touch_init(void);
int hb_bsp_touch_scan(uint16_t* x, uint16_t* y);
void hb_bsp_backlight(int on);
void hb_bsp_i2c_scan(void);
void hb_bsp_paint_bars(void* panel_handle);
esp_err_t hb_bsp_motor_init(void);
void hb_bsp_motor_pulse(uint8_t percent, uint32_t ms);
void hb_bsp_motor_stop(void);
}

/* 传感器自检与 50 Hz 采样（bringup_i2c.cpp / imu_sample.cpp） */
extern "C" void hb_bringup_i2c_mpu(void);
extern "C" void hb_start_imu_sampling(void);
extern "C" uint32_t hb_imu_steps(void);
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

/* A 重构后的 HapticService 通过该接口调用马达；C 隔离层不暴露给业务/界面层。 */
class BoardHapticOutput final : public hb::HapticOutput {
public:
    void pulse(uint8_t percent, uint32_t durationMs) override {
        hb_bsp_motor_pulse(percent, durationMs);
    }
    void stop() override { hb_bsp_motor_stop(); }
};

/* AppController 的 localHour 用于切换久坐免打扰。系统未对时（RTC 仍是 1970）时
 * 返回 -1，不能把“00 点”当成真实本地时间；对时后按项目约定换算为 UTC+8 的小时。 */
int localHourUtc8() {
    const std::time_t now = std::time(nullptr);
    if (now < static_cast<std::time_t>(946684800)) {  // 2000-01-01T00:00:00Z
        return -1;
    }
    const std::time_t utc8 = now + 8 * 3600;
    std::tm tm{};
    if (gmtime_r(&utc8, &tm) == nullptr) {
        return -1;
    }
    return tm.tm_hour;
}

/* ==== 换帧握手（修复画面上下抖动，来自 2cfa80a 的版本，合并时被误覆盖）====
 * 现象：整幅画面快速上下抽动。原因是 flush 提交新帧后立刻让 LVGL 复用旧缓冲，
 * 而面板 DMA 可能还在读那块缓冲 → 换帧时序打架。
 * 做法：RGB 驱动每读完一帧会回调 on_bounce_frame_finish，在回调里给信号量；
 * flush 提交后必须等到这个通知（说明驱动已经切到新帧）才 flush_ready，
 * 这样 LVGL 的重绘永远落在 DMA 不读的那块缓冲上。
 * 等待超时就重启传输（esp_lcd_rgb_panel_restart）并打日志，便于现场判断是不是
 * PSRAM 带宽不够/时序被别的任务打断。 */
constexpr TickType_t kFrameTimeout = pdMS_TO_TICKS(100);
StaticSemaphore_t g_frame_done_storage;
SemaphoreHandle_t g_frame_done = nullptr;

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

/* 方案 A（带换帧握手）：LVGL 在 fb1 里画，提交后等驱动确认换帧，再复用另一块。
 * 换帧完成回调：驱动读完上一帧、切到新帧后触发，这里给信号量唤醒 flush 线程。 */
bool IRAM_ATTR on_bounce_frame_done(esp_lcd_panel_handle_t,
                                    const esp_lcd_rgb_panel_event_data_t*, void* context) {
    /* 注册发生在面板启动后：驱动先设回调、再设 context，这里要做空判断 */
    if (context == nullptr) {
        return false;
    }
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(context), &wake);
    return wake == pdTRUE;
}

/* ==== 只读性能探针（P0）====
 * 只在原有 flush 回调与主循环里记时间戳，不改握手顺序、缓冲区或面板参数。
 * flush 回调由 LVGL 任务唯一写入；主循环只做原子读取。累计量用 uint32 回绕差值，
 * 2 秒窗口内远小于 2^32 us；各"最大"值是启动以来累计最大值，均值按本窗口计算。 */
std::atomic<uint32_t> g_flush_count{0};
std::atomic<uint32_t> g_flush_timeout_count{0};
std::atomic<uint32_t> g_flush_wait_sum_us{0};
std::atomic<uint32_t> g_flush_wait_max_us{0};
std::atomic<uint32_t> g_frame_interval_sum_us{0};
std::atomic<uint32_t> g_frame_interval_max_us{0};
std::atomic<uint32_t> g_frame_interval_count{0};

void lvgl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    auto* panel = static_cast<esp_lcd_panel_handle_t>(lv_display_get_user_data(disp));
    const int64_t flush_enter_us = esp_timer_get_time();
    static int64_t last_flush_enter_us = 0;
    if (last_flush_enter_us != 0) {
        const uint32_t interval_us = static_cast<uint32_t>(flush_enter_us - last_flush_enter_us);
        g_frame_interval_sum_us.fetch_add(interval_us, std::memory_order_relaxed);
        const uint32_t prev_max = g_frame_interval_max_us.load(std::memory_order_relaxed);
        if (interval_us > prev_max) {
            g_frame_interval_max_us.store(interval_us, std::memory_order_relaxed);
        }
        g_frame_interval_count.fetch_add(1, std::memory_order_relaxed);
    }
    last_flush_enter_us = flush_enter_us;

    /* 提交本次画好的那一块（FULL 模式下 area 就是整屏） */
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1,
                                             area->y2 + 1, px_map));

    /* 提交后清掉旧通知；等下一次通知到来，说明驱动已读完旧帧并选中本次提交的帧 */
    const int64_t wait_start_us = esp_timer_get_time();
    xSemaphoreTake(g_frame_done, 0);
    uint32_t timeouts = 0;
    while (xSemaphoreTake(g_frame_done, kFrameTimeout) != pdTRUE) {
        ++timeouts;
        ESP_LOGW(kTag, "等待 RGB 帧切换超时，请求在下一个 VSYNC 恢复传输");
        ESP_ERROR_CHECK(esp_lcd_rgb_panel_restart(panel));
    }
    const uint32_t waited_us = static_cast<uint32_t>(esp_timer_get_time() - wait_start_us);
    if (timeouts != 0) {
        g_flush_timeout_count.fetch_add(timeouts, std::memory_order_relaxed);
    }
    g_flush_wait_sum_us.fetch_add(waited_us, std::memory_order_relaxed);
    const uint32_t prev_wait_max = g_flush_wait_max_us.load(std::memory_order_relaxed);
    if (waited_us > prev_wait_max) {
        g_flush_wait_max_us.store(waited_us, std::memory_order_relaxed);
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

    /* 换帧握手：注册驱动回调，context 就是信号量 */
    g_frame_done = xSemaphoreCreateBinaryStatic(&g_frame_done_storage);
    if (g_frame_done == nullptr) {
        ESP_LOGE(kTag, "创建换帧信号量失败");
        return false;
    }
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
    /* 保持 esp_lvgl_port 默认 4 会让耗时渲染被同核其他任务挤占；小幅提到 5，
       仍远低于刷新时序敏感的 Wi-Fi/定时器服务任务，不做跨核迁移。 */
    port_cfg.task_priority = 5;
    /* 与面板中断同核：否则可能另一核先把旧通知清掉，才轮到这条通知送达，
       握手就永远等不到，表现为周期性"帧切换超时"和画面抽动。 */
    port_cfg.task_affinity = xPortGetCoreID();
    ESP_LOGI(kTag, "LVGL 任务配置: core %d / 优先级 %d / 栈 %u",
             (int)port_cfg.task_affinity, port_cfg.task_priority,
             (unsigned)port_cfg.task_stack);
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
    /* 双缓冲：驱动上电先读 fb0，所以 LVGL 的首帧画在 fb1，之后两者交替 */
    lv_display_set_buffers(disp, fb1, fb0,
                           static_cast<uint32_t>(kHres * kVres * kBytesPerPixel),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lvgl_port_unlock();

    ESP_LOGI(kTag, "显示设备就绪 %ux%u (RGB565 双缓冲，等待换帧: 画 fb1=%p / 次 fb0=%p)",
             (unsigned)kHres, (unsigned)kVres, fb1, fb0);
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
    static BoardHapticOutput motor;
    const esp_err_t motor_err = hb_bsp_motor_init();
    if (motor_err != ESP_OK) {
        ESP_LOGW(kTag, "振动马达初始化失败: %s", esp_err_to_name(motor_err));
    }
    static hb::EventBus bus;
    static hb::AppController app(bus, &motor);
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
    static app::UiBridge bridge(bus, app.stepService(), app.sedentaryService(), app.settings(),
                                app.haptics(), app.stateMutex());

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
    /* EventBus 的发布者可能是任意任务；桥只入线程安全队列，真正的 LVGL 操作在 tick 内。 */
    bus.subscribe(hb::EventType::Alert, [](const hb::Event& event) {
        bridge.onEvent(event);
    });
    bus.subscribe(hb::EventType::AlertCleared, [](const hb::Event& event) {
        bridge.onEvent(event);
    });

    /* 刷新任务：UiBridge::tick 内部已按 port 加锁，这里不能再套锁 */
    uint32_t last_report = 0;
    uint32_t last_count = 0;
    uint32_t last_interval_count = 0;
    uint32_t last_interval_sum = 0;
    uint32_t last_wait_sum = 0;
    int64_t last_loop_us = esp_timer_get_time();
    uint32_t loop_count = 0;
    uint32_t loop_sum_us = 0;
    uint32_t loop_max_us = 0;
    while (true) {
        const int64_t loop_now_us = esp_timer_get_time();
        const uint32_t loop_delta_us = static_cast<uint32_t>(loop_now_us - last_loop_us);
        last_loop_us = loop_now_us;
        loop_sum_us += loop_delta_us;
        ++loop_count;
        if (loop_delta_us > loop_max_us) {
            loop_max_us = loop_delta_us;
        }
        const uint32_t now_ms = static_cast<uint32_t>(loop_now_us / 1000);
        const uint32_t steps = hb_imu_steps();
        /* 业务与界面共享同一把递归状态锁，顺序与 docs/ui-debug.md §6.3 一致。 */
        app.tick(loop_now_us, steps, localHourUtc8());
        bridge.tick(now_ms, steps);

        /* 每 2 秒报一次真实刷屏频率 + 只读性能探针（均值取本窗口，最大为累计） */
        if (now_ms - last_report >= 2000u) {
            const uint32_t cur = g_flush_count.load(std::memory_order_relaxed);
            const uint32_t submitted = cur - last_count;
            const uint32_t hz = submitted / 2u;
            const uint32_t interval_count = g_frame_interval_count.load(std::memory_order_relaxed);
            const uint32_t interval_sum = g_frame_interval_sum_us.load(std::memory_order_relaxed);
            const uint32_t interval_samples = interval_count - last_interval_count;
            const uint32_t interval_avg_us =
                interval_samples != 0 ? (interval_sum - last_interval_sum) / interval_samples : 0u;
            const uint32_t wait_sum = g_flush_wait_sum_us.load(std::memory_order_relaxed);
            const uint32_t wait_avg_us = submitted != 0 ? (wait_sum - last_wait_sum) / submitted : 0u;
            const uint32_t timeouts = g_flush_timeout_count.load(std::memory_order_relaxed);
            const uint32_t loop_avg_us = loop_count != 0 ? loop_sum_us / loop_count : 0u;
            ESP_LOGI(kTag, "刷屏频率约 %u 次/秒", (unsigned)hz);
            ESP_LOGI(kTag,
                     "性能(2s): 提交 %u 帧 | 帧间隔均值 %u us / 最大(累计) %u us | "
                     "flush 等待均值 %u us / 最大(累计) %u us | 超时累计 %u | "
                     "主循环均值 %u us / 最大 %u us",
                     (unsigned)submitted, (unsigned)interval_avg_us,
                     (unsigned)g_frame_interval_max_us.load(std::memory_order_relaxed),
                     (unsigned)wait_avg_us,
                     (unsigned)g_flush_wait_max_us.load(std::memory_order_relaxed),
                     (unsigned)timeouts, (unsigned)loop_avg_us, (unsigned)loop_max_us);
            last_count = cur;
            last_interval_count = interval_count;
            last_interval_sum = interval_sum;
            last_wait_sum = wait_sum;
            loop_count = 0;
            loop_sum_us = 0;
            loop_max_us = 0;
            last_report = now_ms;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
