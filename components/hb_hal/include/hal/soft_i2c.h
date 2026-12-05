#pragma once

#include <cstddef>
#include <cstdint>

#include "driver/gpio.h"
#include "esp_err.h"
#include "hal/i2c_link.h"

namespace hb {

/// GPIO 位翻转实现的 I2C 主机。
///
/// 为什么用它：ESP32-S3 只有 2 个 I2C 控制器，本板 I2C_NUM_0（41/42，XL9555 等
/// 板载器件）与 I2C_NUM_1（38/39，GT9xxx 触摸）都已占用，开不出第三条硬件总线。
/// 而 38/39 没有引到任何排针上，所以外接传感器换到空闲 GPIO 上用软件 I2C。
///
/// 适用场景：低速、偶尔读几个字节的器件（TMP117 每 125 ms 读 2 字节 ≈ 几十字节/秒）。
/// 默认 100 kHz 下每位约 10 us，一次两字节读大约 0.5 ms。
///
/// 电气前提：SDA/SCL 必须有上拉（模块板载 4.7 kΩ 即可，内部上拉只是兜底）。
class SoftI2c : public I2cLink {
public:
    /// 配置两条 GPIO 并释放总线（两者都置高）。
    esp_err_t begin(gpio_num_t sda, gpio_num_t scl, uint32_t hz = 100000);

    /// 释放引脚（扫描候选脚位时用，避免下一组沿用上一组的配置）。
    void end();

    bool read(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len) override;
    bool write(uint8_t addr, uint8_t reg, uint8_t value) override;
    bool writeBytes(uint8_t addr, uint8_t reg, const uint8_t* data, size_t len) override;

    /// 只发地址看有没有 ACK（现场查地址用）。
    bool probe(uint8_t addr);

    bool ready() const { return m_ready; }
    gpio_num_t sda() const { return m_sda; }
    gpio_num_t scl() const { return m_scl; }

private:
    void start();
    void stop();
    /// 发一个字节，返回 true 表示从机回了 ACK。
    bool writeByte(uint8_t value);
    /// 收一个字节；`ack` 为 true 时主机回 ACK，否则回 NACK。
    uint8_t readByte(bool ack);
    void delayHalf() const;

    gpio_num_t m_sda = GPIO_NUM_NC;
    gpio_num_t m_scl = GPIO_NUM_NC;
    uint32_t m_halfUs = 5;
    bool m_ready = false;
};

}  // namespace hb