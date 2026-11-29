#pragma once

#include <cstdint>

#include "common/types.h"
#include "driver/sensor.h"
#include "hal/i2c_bus.h"

namespace hb {

/// MPU6050：±4 g、±500 deg/s、DLPF 21 Hz、50 Hz 采样。
class Mpu6050 final : public Sensor {
public:
    explicit Mpu6050(I2CBus& bus, uint8_t addr = 0x68);

    bool begin() override;
    bool read(ImuFrame& frame);

    const char* name() const override { return "MPU6050"; }
    uint8_t address() const override { return m_addr; }

    /// 零偏校准结果，单位与 ImuFrame 一致（g / deg/s）。
    struct Bias {
        float ax = 0.0f;
        float ay = 0.0f;
        float az = 0.0f;
        float gx = 0.0f;
        float gy = 0.0f;
        float gz = 0.0f;
    };

    /// 静态零偏校准。
    ///
    /// 前提：调用期间板子必须【静止】且【平放，z 轴朝上】。
    /// - 陀螺：静止时真值为 0，均值即零偏，直接扣除；
    /// - 加速度：静止时真值应为 (0, 0, 1) g，零偏 = 均值 - (0, 0, 1)，
    ///   扣除后 az ≈ 1.000 g、ax/ay ≈ 0。
    ///
    /// 校准时长 = samples × intervalMs，默认 100 × 20 ms = 2 s（与 50 Hz 输出对齐）。
    /// 返回 false 表示采集到的加速度模长明显偏离 1 g（可能没放平、或在动）。
    bool calibrate(uint16_t samples = 100, uint16_t intervalMs = 20);

    const Bias& bias() const { return m_bias; }
    bool calibrated() const { return m_calibrated; }

private:
    /// 读一帧，不做零偏扣除（校准期间使用原始值）。
    bool readRaw(ImuFrame& frame);

    I2CBus& m_bus;
    uint8_t m_addr;
    Bias m_bias{};
    bool m_calibrated = false;
};

}  // namespace hb
