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

    /// 零偏校准结果。
    ///
    /// 陀螺：静止真值为 0，按轴扣除均值即可，与设备姿态无关。
    /// 加速度：**不按轴扣零偏**。设备戴在手腕上时姿态一直在变，
    /// 按轴扣会把手腕姿态造成的重力分量当成零偏，换个姿势就全错。
    /// 因此只记录模长缩放系数，把静止时的 |a| 归一化到 1 g，
    /// 方向信息完整保留，任何姿态都自洽。
    struct Bias {
        float ax = 0.0f;  // 仅用于日志显示（校准时的三轴均值）
        float ay = 0.0f;
        float az = 0.0f;
        float gx = 0.0f;  // 陀螺零偏，实际扣除
        float gy = 0.0f;
        float gz = 0.0f;
        float accelScale = 1.0f;  // 加速度模长缩放系数
        float restNorm = 0.0f;    // 校准时的 |a| 实测值
    };

    /// 静态零偏校准。
    ///
    /// 前提：调用期间设备必须【静止】，**姿态不限**（平放、竖戴都可以）。
    /// - 陀螺：静止时真值为 0，均值即零偏，直接扣除；
    /// - 加速度：只做模长归一化，静止时 |a| 应接近 1 g。
    ///
    /// 校准时长 = samples × intervalMs，默认 100 × 20 ms = 2 s（与 50 Hz 输出对齐）。
    /// 返回 false 表示 |a| 明显偏离 1 g（可能在动，或芯片异常）。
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
