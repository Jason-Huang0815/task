#include "driver/mpu6050.h"

#include <cmath>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace hb {
namespace {
const char* kTag = "mpu6050";
constexpr uint8_t kWhoAmI = 0x75;
constexpr uint8_t kConfig = 0x1A;
constexpr uint8_t kSampleRateDiv = 0x19;
constexpr uint8_t kGyroConfig = 0x1B;
constexpr uint8_t kAccelConfig = 0x1C;
constexpr uint8_t kPowerMgmt = 0x6B;
constexpr uint8_t kAccelXoutH = 0x3B;

inline int16_t toInt16(uint8_t hi, uint8_t lo) {
    return static_cast<int16_t>((static_cast<uint16_t>(hi) << 8) | lo);
}

/// 常见的 MPU6050 / MPU6500 系列 WHO_AM_I 取值。
///
/// 正品 MPU6050 是 0x68，但市面上大量 GY-521 模块用的是兼容芯片，
/// 会返回 0x70 / 0x74 / 0x98。这一族芯片的寄存器地图（0x19/0x1A/0x1B/0x1C/
/// 0x6B/0x3B 以及量程系数 8192 LSB/g、65.5 LSB/(deg/s)）与 MPU6050 兼容，
/// 因此按白名单接受，而不是死认 0x68。
inline bool isKnownWhoAmI(uint8_t id) {
    switch (id) {
        case 0x68:  // MPU6050 正品
        case 0x70:  // MPU6500
        case 0x74:  // MPU6050 兼容芯片（本项目实测模块）
        case 0x98:  // ICM-20689 / MPU6500 兼容
            return true;
        default:
            return false;
    }
}
}  // namespace

Mpu6050::Mpu6050(I2CBus& bus, uint8_t addr) : m_bus(bus), m_addr(addr) {}

bool Mpu6050::begin() {
    uint8_t id = 0;
    if (!m_bus.read(m_addr, kWhoAmI, &id, 1)) {
        ESP_LOGE(kTag, "read WHO_AM_I failed at 0x%02X", m_addr);
        return false;
    }
    if (!isKnownWhoAmI(id)) {
        ESP_LOGE(kTag, "WHO_AM_I unknown: 0x%02X (expected 0x68/0x70/0x74/0x98)", id);
        return false;
    }
    ESP_LOGI(kTag, "WHO_AM_I = 0x%02X", id);

    m_bus.write(m_addr, kPowerMgmt, 0x80);  // 复位
    vTaskDelay(pdMS_TO_TICKS(100));
    m_bus.write(m_addr, kPowerMgmt, 0x01);      // 时钟源 PLL
    m_bus.write(m_addr, kSampleRateDiv, 19);    // 1 kHz / (1+19) = 50 Hz
    m_bus.write(m_addr, kConfig, 0x04);         // DLPF 21 Hz
    m_bus.write(m_addr, kGyroConfig, 0x08);     // ±500 deg/s
    m_bus.write(m_addr, kAccelConfig, 0x08);    // ±4 g

    uint8_t config = 0;
    if (!m_bus.read(m_addr, kConfig, &config, 1) || config != 0x04) {
        ESP_LOGE(kTag, "config readback failed: 0x%02X", config);
        return false;
    }

    ESP_LOGI(kTag, "ready at 0x%02X", m_addr);
    return true;
}

bool Mpu6050::readRaw(ImuFrame& frame) {
    uint8_t b[14] = {};
    if (!m_bus.read(m_addr, kAccelXoutH, b, sizeof(b))) {
        return false;
    }

    frame.ax = static_cast<float>(toInt16(b[0], b[1])) / 8192.0f;   // ±4 g
    frame.ay = static_cast<float>(toInt16(b[2], b[3])) / 8192.0f;
    frame.az = static_cast<float>(toInt16(b[4], b[5])) / 8192.0f;
    frame.gx = static_cast<float>(toInt16(b[8], b[9])) / 65.5f;     // ±500 deg/s
    frame.gy = static_cast<float>(toInt16(b[10], b[11])) / 65.5f;
    frame.gz = static_cast<float>(toInt16(b[12], b[13])) / 65.5f;
    frame.timestampUs = esp_timer_get_time();
    return true;
}

bool Mpu6050::read(ImuFrame& frame) {
    if (!readRaw(frame)) {
        return false;
    }

    /* 陀螺扣零偏；加速度只做模长归一化（姿态无关）。
 * 未校准时 m_accelScale = 1、m_bias 全 0，行为与校准前一致。 */
    const float scale = m_bias.accelScale;
    frame.ax *= scale;
    frame.ay *= scale;
    frame.az *= scale;
    frame.gx -= m_bias.gx;
    frame.gy -= m_bias.gy;
    frame.gz -= m_bias.gz;
    return true;
}

bool Mpu6050::calibrate(uint16_t samples, uint16_t intervalMs) {
    if (samples == 0) {
        return false;
    }

    m_calibrated = false;

    /* 丢弃第一帧：芯片刚唤醒时寄存器还是无效值 */
    ImuFrame warmup{};
    if (!readRaw(warmup)) {
        ESP_LOGE(kTag, "calibrate: warmup read failed");
        return false;
    }

    double sa[3] = {0.0, 0.0, 0.0};
    double sg[3] = {0.0, 0.0, 0.0};
    uint16_t good = 0;

    for (uint16_t i = 0; i < samples; ++i) {
        ImuFrame f{};
        if (readRaw(f)) {
            sa[0] += f.ax;
            sa[1] += f.ay;
            sa[2] += f.az;
            sg[0] += f.gx;
            sg[1] += f.gy;
            sg[2] += f.gz;
            ++good;
        }
        vTaskDelay(pdMS_TO_TICKS(intervalMs));
    }

    if (good < samples / 2) {
        ESP_LOGE(kTag, "calibrate: too many read failures (%u/%u)", good, samples);
        return false;
    }

    const double n = static_cast<double>(good);
    Bias raw{};
    raw.ax = static_cast<float>(sa[0] / n);
    raw.ay = static_cast<float>(sa[1] / n);
    raw.az = static_cast<float>(sa[2] / n);
    raw.gx = static_cast<float>(sg[0] / n);
    raw.gy = static_cast<float>(sg[1] / n);
    raw.gz = static_cast<float>(sg[2] / n);

    const float norm = std::sqrt(raw.ax * raw.ax + raw.ay * raw.ay + raw.az * raw.az);
    const float tiltDeg =
        std::acos(std::fmin(1.0f, raw.az / (norm > 1e-6f ? norm : 1.0f))) * 180.0f / 3.14159265f;

    ESP_LOGI(kTag, "calibrate: %u frames, |a| = %.4f g, 重力与 z 轴夹角 %.1f deg (仅供参考，不参与补偿)",
             good, norm, tiltDeg);

    if (norm < 0.85f || norm > 1.15f) {
        ESP_LOGW(kTag, "calibrate: |a| 偏离 1 g 太多，校准时可能在动或芯片异常");
        return false;
    }

    /* 陀螺：静止真值为 0，均值即零偏（与姿态无关，可直接扣） */
    m_bias.gx = raw.gx;
    m_bias.gy = raw.gy;
    m_bias.gz = raw.gz;

    /* 加速度：设备姿态不定（戴在手腕上会一直变），绝不能按轴扣零偏。
     * 只把静止时的模长归一化到 1 g，方向信息原样保留。 */
    m_bias.ax = raw.ax;
    m_bias.ay = raw.ay;
    m_bias.az = raw.az;
    m_bias.restNorm = norm;
    m_bias.accelScale = 1.0f / norm;

    m_calibrated = true;

    ESP_LOGI(kTag, "  陀螺零偏: gx=%+.3f gy=%+.3f gz=%+.3f deg/s", m_bias.gx, m_bias.gy, m_bias.gz);
    ESP_LOGI(kTag, "  加计静止均值: ax=%+.3f ay=%+.3f az=%+.3f g", m_bias.ax, m_bias.ay, m_bias.az);
    ESP_LOGI(kTag, "  加计模长缩放: x%.4f (|a| %.4f -> 1.0000)", m_bias.accelScale, m_bias.restNorm);
    return true;
}

}  // namespace hb
