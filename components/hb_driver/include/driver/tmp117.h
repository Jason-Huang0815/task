#pragma once

#include <cstdint>

#include "common/temp_scale.h"
#include "driver/sensor.h"
#include "hal/i2c_link.h"

namespace hb {

/// TMP117 高精度温度传感器：±0.1 ℃，16 位分辨率，7.8125 m℃/LSB。
///
/// 相对骨架版的三个修正（按传感器资料 38_tmp117 的样例工程移植）：
/// 1. begin() 会走完整流程：读 Device_ID → 软复位 → 等 EEPROM_BUSY → 写配置寄存器
///    → 回读校验 → 等第一份有效读数。
///    骨架版从不写配置，而出厂默认 0x0220 解出来是"8 次平均 × 1 s 单次转换"，
///    按样例文档的公式（周期 ≈ 平均次数 × 单次转换时间）约 8 秒才产生一个新读数。
///    于是按 1 Hz 去读会连续读到同一个值，很容易被误判成"传感器卡死"。
/// 2. 0x8000（复位默认值）判为无效，不再换算成 -256 ℃ 送到屏幕上。
/// 3. Device_ID 只比低 12 位（高 4 位是版本号），并同时接受 TMP116 的 0x0116。
///
/// 约定：本类不碰 lvgl、不做业务判断（分层规则见 tools/check_layers.py）。
class Tmp117 final : public Sensor {
public:
    /// 平均次数 AVG[1:0]：次数越多噪声越小，但产生新读数越慢。
    enum class Average : uint8_t {
        None = 0,  // 不平均（1 次采样）
        X8 = 1,    // 8 次平均
        X32 = 2,   // 32 次平均
        X64 = 3,   // 64 次平均
    };

    /// 单次转换时间 CONV[2:0]
    enum class Conversion : uint8_t {
        Ms15_5 = 0,
        Ms125 = 1,
        Ms250 = 2,
        Ms500 = 3,
        S1 = 4,
        S4 = 5,
        S8 = 6,
        S16 = 7,
    };

    /// 一次读取的完整结果
    struct Sample {
        int16_t raw = temp::kInvalidRaw;  // 温度寄存器原始值
        float celsius = 0.0f;             // 换算后的温度
        bool dataReady = false;           // 配置寄存器的 DATA_READY 位
        bool valid = false;               // 不是 0x8000 且落在量程内
    };

    /// 默认 8 次平均 × 15.5 ms ≈ 124 ms 出一个新读数。
    /// 采样任务按 200 ms 读一次，每次都能拿到新值，再由服务层做 5 点平均。
    static constexpr Average kDefaultAverage = Average::X8;
    static constexpr Conversion kDefaultConversion = Conversion::Ms15_5;

    explicit Tmp117(I2cLink& bus, uint8_t addr = 0x48);

    /// 完整初始化；失败时日志会指出断在哪一步。
    bool begin() override;

    /// 只取温度；读到无效值返回 false。
    bool readCelsius(float& celsius);

    /// 读一次完整结果（原始值 + 温度 + DATA_READY + 有效性）。
    bool read(Sample& sample);

    /// 只读温度寄存器原始值。
    bool readRaw(int16_t& raw, bool* dataReady = nullptr);

    /// 重新配置更新速率：写配置寄存器并回读校验。
    bool configure(Average average, Conversion conversion);

    /// Device_ID 寄存器的完整 16 位值（初始化成功后有效）。
    uint16_t deviceId() const { return m_deviceId; }

    /// 当前配置下产生一个新读数需要的周期（ms）。
    uint32_t cycleTimeMs() const;

    const char* name() const override { return "TMP117"; }
    uint8_t address() const override { return m_addr; }

private:
    bool readReg16(uint8_t reg, uint16_t& value);
    bool writeReg16(uint8_t reg, uint16_t value);
    bool waitEepromIdle();

    I2cLink& m_bus;
    uint8_t m_addr;
    uint16_t m_deviceId = 0;
    uint16_t m_config = 0;  // 当前配置寄存器可读写位（bit[11:0]）
};

}  // namespace hb