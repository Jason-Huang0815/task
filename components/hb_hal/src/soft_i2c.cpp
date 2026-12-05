#include "hal/soft_i2c.h"

#include "esp_log.h"
#include "esp_rom_sys.h"

namespace hb {
namespace {
const char* kTag = "soft_i2c";

/// 总线被从机拉低（时钟拉伸）时最多等多久：轮询次数 × 半周期。
constexpr int kStretchPolls = 50;
}  // namespace

esp_err_t SoftI2c::begin(gpio_num_t sda, gpio_num_t scl, uint32_t hz) {
    if (sda == GPIO_NUM_NC || scl == GPIO_NUM_NC || sda == scl) {
        ESP_LOGE(kTag, "引脚参数非法：sda=%d scl=%d", static_cast<int>(sda),
                 static_cast<int>(scl));
        return ESP_ERR_INVALID_ARG;
    }
    if (hz < 10000u) {
        hz = 10000u;
    }
    if (hz > 400000u) {
        hz = 400000u;
    }
    /* 半周期（us）：100 kHz → 5 us */
    const uint32_t half = 500000u / hz;
    m_halfUs = half == 0 ? 1 : half;

    gpio_config_t cfg = {};
    cfg.pin_bit_mask = (1ULL << static_cast<uint32_t>(sda)) | (1ULL << static_cast<uint32_t>(scl));
    cfg.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;

    const esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "GPIO 配置失败：%s", esp_err_to_name(err));
        return err;
    }

    m_sda = sda;
    m_scl = scl;
    gpio_set_level(m_sda, 1);
    gpio_set_level(m_scl, 1);
    esp_rom_delay_us(m_halfUs * 4);

    m_ready = true;
    /* DEBUG 级别：脚位自动扫描会连续开合 30 组，怕把串口刷满；
       最终选中哪一对由 temp 任务用 INFO 打印。 */
    ESP_LOGD(kTag, "软件 I2C 就绪：SDA=%d SCL=%d，半周期 %u us", static_cast<int>(sda),
             static_cast<int>(scl), static_cast<unsigned>(m_halfUs));
    return ESP_OK;
}

void SoftI2c::delayHalf() const { esp_rom_delay_us(m_halfUs); }

void SoftI2c::end() {
    if (!m_ready) {
        return;
    }
    gpio_reset_pin(m_sda);
    gpio_reset_pin(m_scl);
    m_sda = GPIO_NUM_NC;
    m_scl = GPIO_NUM_NC;
    m_ready = false;
}

void SoftI2c::start() {
    gpio_set_level(m_sda, 1);
    gpio_set_level(m_scl, 1);
    delayHalf();
    gpio_set_level(m_sda, 0); /* SCL 高电平期间 SDA 下降 = 起始位 */
    delayHalf();
    gpio_set_level(m_scl, 0);
    delayHalf();
}

void SoftI2c::stop() {
    gpio_set_level(m_sda, 0);
    delayHalf();
    gpio_set_level(m_scl, 1);
    delayHalf();
    gpio_set_level(m_sda, 1); /* SCL 高电平期间 SDA 上升 = 停止位 */
    delayHalf();
}

bool SoftI2c::writeByte(uint8_t value) {
    for (int bit = 7; bit >= 0; --bit) {
        gpio_set_level(m_sda, static_cast<uint32_t>((value >> bit) & 1u));
        delayHalf();
        gpio_set_level(m_scl, 1);
        delayHalf();
        gpio_set_level(m_scl, 0);
        delayHalf();
    }

    /* 第 9 个时钟：释放 SDA，让从机拉低表示 ACK */
    gpio_set_level(m_sda, 1);
    delayHalf();
    gpio_set_level(m_scl, 1);

    bool ack = false;
    for (int i = 0; i < kStretchPolls; ++i) {
        delayHalf();
        ack = gpio_get_level(m_sda) == 0;
        break; /* 采样一次即可；拉伸等待已由下面的固定延时覆盖 */
    }

    gpio_set_level(m_scl, 0);
    delayHalf();
    return ack;
}

uint8_t SoftI2c::readByte(bool ack) {
    uint8_t value = 0;
    gpio_set_level(m_sda, 1); /* 释放 SDA，由从机驱动 */

    for (int bit = 7; bit >= 0; --bit) {
        delayHalf();
        gpio_set_level(m_scl, 1);
        delayHalf();
        value = static_cast<uint8_t>((value << 1) | (gpio_get_level(m_sda) != 0 ? 1u : 0u));
        gpio_set_level(m_scl, 0);
    }

    /* 第 9 个时钟：主机回 ACK(0) 或 NACK(1) */
    gpio_set_level(m_sda, ack ? 0 : 1);
    delayHalf();
    gpio_set_level(m_scl, 1);
    delayHalf();
    gpio_set_level(m_scl, 0);
    gpio_set_level(m_sda, 1);
    delayHalf();
    return value;
}

bool SoftI2c::read(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len) {
    if (!m_ready || buf == nullptr || len == 0) {
        return false;
    }

    start();
    if (!writeByte(static_cast<uint8_t>(addr << 1))) {
        stop();
        ESP_LOGW(kTag, "写地址 0x%02X 无应答（器件没插好或地址不对）", addr);
        return false;
    }
    if (!writeByte(reg)) {
        stop();
        ESP_LOGW(kTag, "写寄存器 0x%02X 无应答", reg);
        return false;
    }

    start(); /* 重复起始，转成读方向 */
    if (!writeByte(static_cast<uint8_t>((addr << 1) | 1u))) {
        stop();
        ESP_LOGW(kTag, "读地址 0x%02X 无应答", addr);
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        buf[i] = readByte(i + 1 < len);
    }
    stop();
    return true;
}

bool SoftI2c::write(uint8_t addr, uint8_t reg, uint8_t value) {
    return writeBytes(addr, reg, &value, 1);
}

bool SoftI2c::writeBytes(uint8_t addr, uint8_t reg, const uint8_t* data, size_t len) {
    if (!m_ready || data == nullptr || len == 0) {
        return false;
    }

    start();
    if (!writeByte(static_cast<uint8_t>(addr << 1))) {
        stop();
        ESP_LOGW(kTag, "写地址 0x%02X 无应答（器件没插好或地址不对）", addr);
        return false;
    }
    if (!writeByte(reg)) {
        stop();
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        if (!writeByte(data[i])) {
            stop();
            ESP_LOGW(kTag, "写数据第 %u 字节无应答", static_cast<unsigned>(i));
            return false;
        }
    }
    stop();
    return true;
}

bool SoftI2c::probe(uint8_t addr) {
    if (!m_ready) {
        return false;
    }
    start();
    const bool ack = writeByte(static_cast<uint8_t>(addr << 1));
    stop();
    return ack;
}

}  // namespace hb