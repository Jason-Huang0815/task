#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "hal/i2c_link.h"

namespace hb {

/// 硬件 I2C 总线（Meyers 单例）。
///
/// - 板载器件与触摸共用这条总线，一次事务持锁；
/// - 每个从机地址惰性创建 device handle；
/// - 读失败自动重试 3 次并记录地址与寄存器；
/// - 没有脚位可分硬件总线的外接器件走 `SoftI2c`，两者同为 `I2cLink`。
class I2CBus : public I2cLink {
public:
    static I2CBus& instance();

    I2CBus(const I2CBus&) = delete;
    I2CBus& operator=(const I2CBus&) = delete;

    /// 初始化总线。重复调用返回 ESP_OK。
    esp_err_t begin(gpio_num_t sda, gpio_num_t scl, uint32_t hz = 400000);

    /// 复用一条已经创建好的总线（例如板级驱动已经建好的触摸总线），
    /// 避免同一组引脚被创建两次。重复调用返回 ESP_OK。
    esp_err_t attach(i2c_master_bus_handle_t bus, uint32_t hz = 400000);

    bool read(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len) override;
    bool write(uint8_t addr, uint8_t reg, uint8_t value) override;
    bool writeBytes(uint8_t addr, uint8_t reg, const uint8_t* data, size_t len) override;

    /// 扫描 0x08–0x77，日志输出在线设备（自检用）。
    void scan() const;

    /// 传输统计（只增不减，供串口自检 / 性能日志读取）。
    struct Stats {
        uint32_t reads = 0;         ///< 成功读次数
        uint32_t writes = 0;        ///< 成功写次数
        uint32_t fails = 0;         ///< 重试后仍失败的次数
        esp_err_t lastErr = ESP_OK; ///< 最近一次失败的原始错误码（TIMEOUT / NACK 可区分）
    };
    Stats stats() const;

private:
    I2CBus() = default;

    /// 调用者必须持有 m_mutex。
    i2c_master_dev_handle_t deviceFor(uint8_t addr);

    static constexpr int kMaxDevices = 8;

    struct Device {
        uint8_t addr = 0;
        i2c_master_dev_handle_t handle = nullptr;
    };

    mutable std::mutex m_mutex;
    mutable Stats m_stats;
    i2c_master_bus_handle_t m_bus = nullptr;
    uint32_t m_hz = 400000;
    Device m_devices[kMaxDevices]{};
    int m_deviceCount = 0;
};

}  // namespace hb
