/**
 * @file    bringup_i2c.cpp
 * @brief   P1 自检：I2C 总线 + MPU6050 数据读取
 *
 * 接线（当前实物）：
 *   MPU6050 VCC → 3V3
 *   MPU6050 GND → GND
 *   MPU6050 SDA → GPIO38
 *   MPU6050 SCL → GPIO39
 *   MPU6050 AD0 → GND（地址 0x68）
 *
 * 验证顺序，一步一步来，哪一步断了日志会直接指出：
 *   1) 初始化总线（400 kHz）
 *   2) 扫描 0x08–0x77，看 0x68 在不在
 *   3) 单独读 WHO_AM_I(0x75)，MPU6050 应为 0x68
 *   4) 配置量程 / 采样率 / DLPF
 *   5) 连续读 14 字节原始数据（0x3B~0x48），同时打印原始字节和换算后的物理量
 */

#include <cstdint>

#include "driver/mpu6050.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2c_bus.h"

namespace {

const char* kTag = "bringup";

/* ---- 接线定义（要换脚只改这两行）---- */
constexpr gpio_num_t kSda = GPIO_NUM_38;
constexpr gpio_num_t kScl = GPIO_NUM_39;
constexpr uint8_t kAddr = 0x68;

/* ---- MPU6050 关键寄存器 ---- */
constexpr uint8_t kRegWhoAmI = 0x75;
constexpr uint8_t kRegAccelXoutH = 0x3B;  /* 0x3B~0x48 共 14 字节 */

}  // namespace

/// 供 app_main 调用的一次性自检入口。
extern "C" void hb_bringup_i2c_mpu() {
    /* 原生 USB 口在芯片复位后会重新枚举，开机最初约 1 秒的日志会丢。
     * 这里先等 2 秒，等电脑重新认到串口，再开始打印自检结果。 */
    vTaskDelay(pdMS_TO_TICKS(2000));

    ESP_LOGI(kTag, "======== I2C / MPU6050 自检开始 ========");
    ESP_LOGI(kTag, "接线: SDA=GPIO%d  SCL=GPIO%d  地址=0x%02X", static_cast<int>(kSda),
             static_cast<int>(kScl), kAddr);

    /* ---------- 第 1 步：初始化总线 ---------- */
    auto& bus = hb::I2CBus::instance();
    esp_err_t err = bus.begin(kSda, kScl, 400000);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "总线初始化失败: %s", esp_err_to_name(err));
        return;
    }

    /* ---------- 第 2 步：扫描总线 ---------- */
    ESP_LOGI(kTag, "--- 扫描总线，期望看到 0x68 ---");
    bus.scan();

    /* ---------- 第 3 步：读 WHO_AM_I ---------- */
    uint8_t who = 0;
    if (!bus.read(kAddr, kRegWhoAmI, &who, 1)) {
        ESP_LOGE(kTag, "读 0x75 失败 —— 器件没应答。先查: 供电/共地/SDA-SCL 是否接反/AD0");
        return;
    }
    if (who == 0x68) {
        ESP_LOGI(kTag, "WHO_AM_I(0x75) = 0x%02X  ✔ 正品 MPU6050", who);
    } else if (who == 0x70 || who == 0x98) {
        ESP_LOGW(kTag, "WHO_AM_I = 0x%02X —— 是 MPU6500 类兼容芯片（驱动目前只认 0x68）", who);
    } else {
        ESP_LOGW(kTag, "WHO_AM_I = 0x%02X 不在预期内", who);
    }

    /* ---------- 第 4 步：配置器件 ---------- */
    hb::Mpu6050 imu(bus, kAddr);
    if (!imu.begin()) {
        ESP_LOGE(kTag, "MPU6050 begin() 失败，停止自检");
        return;
    }

    /* ---------- 第 5 步：连续读 5 帧 ---------- */
    ESP_LOGI(kTag, "--- 连续读 5 帧（每帧间隔 200 ms）---");
    for (int i = 0; i < 5; ++i) {
        uint8_t raw[14] = {};
        if (!bus.read(kAddr, kRegAccelXoutH, raw, sizeof(raw))) {
            ESP_LOGE(kTag, "第 %d 帧读原始数据失败", i + 1);
            break;
        }

        /* 原始字节先打出来，这是 I2C 协议层面真正读到的内容 */
        ESP_LOGI(kTag, "第 %d 帧原始 14 字节: %02X %02X %02X %02X %02X %02X | %02X %02X %02X %02X %02X %02X | %02X %02X",
                 i + 1, raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], raw[6], raw[7], raw[8], raw[9],
                 raw[10], raw[11], raw[12], raw[13]);

        /* 再用驱动换算成物理量（内部会再读一次，属正常开销）*/
        hb::ImuFrame f{};
        if (imu.read(f)) {
            ESP_LOGI(kTag, "        换算后: ax=%+.3f ay=%+.3f az=%+.3f g | gx=%+.2f gy=%+.2f gz=%+.2f deg/s",
                     f.ax, f.ay, f.az, f.gx, f.gy, f.gz);
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    ESP_LOGI(kTag, "======== 自检结束 ========");
}