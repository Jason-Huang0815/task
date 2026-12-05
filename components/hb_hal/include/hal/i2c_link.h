#pragma once

#include <cstddef>
#include <cstdint>

namespace hb {

/// I2C 从机访问的抽象。
///
/// 为什么要有这一层：本板的两条硬件 I2C（I2C_NUM_0 = 41/42 板载器件，
/// I2C_NUM_1 = 38/39 触摸）已经把 ESP32-S3 的两个控制器占满，外接的 TMP117
/// 既没脚位可插、也没硬件总线可分。抽象出来后，`Tmp117` 既能挂在
/// `I2CBus`（硬件总线）上，也能挂在 `SoftI2c`（GPIO 位翻转）上。
class I2cLink {
public:
    virtual ~I2cLink() = default;

    /// 从 `reg` 起连读 `len` 字节（写寄存器地址 + 重复起始 + 读）。
    virtual bool read(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len) = 0;
    /// 写单个字节到 `reg`。
    virtual bool write(uint8_t addr, uint8_t reg, uint8_t value) = 0;
    /// 从 `reg` 起连写 `len` 字节。
    virtual bool writeBytes(uint8_t addr, uint8_t reg, const uint8_t* data, size_t len) = 0;
};

}  // namespace hb