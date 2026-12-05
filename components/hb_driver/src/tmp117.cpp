#include "driver/tmp117.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace hb {
namespace {

const char* kTag = "tmp117";

// ---- 寄存器地址（datasheet 7.6 节）----
constexpr uint8_t kRegTempResult = 0x00;  // 温度结果，只读，复位值 0x8000
constexpr uint8_t kRegConfig = 0x01;      // 配置，复位值 0x0220
constexpr uint8_t kRegDeviceId = 0x0F;    // 器件 ID，低 12 位是标识，高 4 位是版本

// ---- Device_ID ----
constexpr uint16_t kIdMask = 0x0FFF;
constexpr uint16_t kDeviceTmp117 = 0x0117;
constexpr uint16_t kDeviceTmp116 = 0x0116;  // 同系列，分辨率一致，可继续用

// ---- 配置寄存器位定义 ----
// ★ SOFT_RESET 在 bit1（TMP116 在 bit13），两者不通用 ★
constexpr uint16_t kCfgSoftReset = 1u << 1;
constexpr int kCfgAvgShift = 5;
constexpr uint16_t kCfgAvgMask = 0x3u << kCfgAvgShift;
constexpr int kCfgConvShift = 7;
constexpr uint16_t kCfgConvMask = 0x7u << kCfgConvShift;
constexpr int kCfgModeShift = 10;
constexpr uint32_t kModeContinuous = 0;  // MOD[1:0] = 00 连续转换 CC1
constexpr uint16_t kCfgEepromBusy = 1u << 12;   // 只读
constexpr uint16_t kCfgDataReady = 1u << 13;    // 只读
constexpr uint16_t kCfgRwMask = 0x0FFF;         // 可读写位

// ---- 时序 ----
constexpr int kResetDelayMs = 10;     // 软复位后等待
constexpr int kEepromRetries = 50;    // 等 EEPROM_BUSY 清零，每次 2 ms
constexpr int kFirstSampleRetries = 60;  // 等第一份非 0x8000 读数，每次 5 ms

uint16_t buildConfig(Tmp117::Average average, Tmp117::Conversion conversion) {
    return static_cast<uint16_t>(
        (static_cast<uint16_t>(average) << kCfgAvgShift) |
        (static_cast<uint16_t>(conversion) << kCfgConvShift) |
        static_cast<uint16_t>(kModeContinuous << kCfgModeShift));
}

const char* averageText(uint16_t config) {
    switch ((config & kCfgAvgMask) >> kCfgAvgShift) {
        case 0: return "不平均";
        case 1: return "8 次平均";
        case 2: return "32 次平均";
        default: return "64 次平均";
    }
}

}  // namespace

Tmp117::Tmp117(I2cLink& bus, uint8_t addr) : m_bus(bus), m_addr(addr) {}

bool Tmp117::readReg16(uint8_t reg, uint16_t& value) {
    uint8_t buffer[2] = {};
    if (!m_bus.read(m_addr, reg, buffer, sizeof(buffer))) {
        return false;
    }
    // TMP117 是高位在前
    value = static_cast<uint16_t>((static_cast<uint16_t>(buffer[0]) << 8) | buffer[1]);
    return true;
}

bool Tmp117::writeReg16(uint8_t reg, uint16_t value) {
    const uint8_t buffer[2] = {static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value & 0xFF)};
    return m_bus.writeBytes(m_addr, reg, buffer, sizeof(buffer));
}

bool Tmp117::waitEepromIdle() {
    for (int i = 0; i < kEepromRetries; ++i) {
        uint16_t config = 0;
        if (!readReg16(kRegConfig, config)) {
            return false;
        }
        if ((config & kCfgEepromBusy) == 0) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    ESP_LOGE(kTag, "EEPROM_BUSY 一直不退出，芯片可能没上电或总线不稳定");
    return false;
}

bool Tmp117::begin() {
    // ---------- 1. 先确认这个地址上真的是 TMP117 ----------
    uint16_t id = 0;
    if (!readReg16(kRegDeviceId, id)) {
        ESP_LOGE(kTag, "读 Device_ID(0x0F) 失败 —— 器件没应答。先查：供电 3.3V / 共地 / SDA-SCL 是否接反 / ADD0");
        return false;
    }

    const uint16_t device = id & kIdMask;
    if (device == kDeviceTmp117) {
        ESP_LOGI(kTag, "识别为 TMP117（Device_ID=0x%04X，版本=%u）", id, static_cast<unsigned>(id >> 12));
    } else if (device == kDeviceTmp116) {
        ESP_LOGW(kTag, "识别为 TMP116（Device_ID=0x%04X），分辨率一致，继续使用", id);
    } else {
        ESP_LOGE(kTag, "Device_ID=0x%04X，不是 TMP117（应为 0x0117）", device);
        ESP_LOGE(kTag, "0x48 上可能是别的芯片（TI ADS1115 默认也是 0x48），请检查是否插错模块");
        return false;
    }
    m_deviceId = id;

    // ---------- 2. 软复位，让寄存器回到已知状态 ----------
    if (!writeReg16(kRegConfig, kCfgSoftReset)) {
        ESP_LOGE(kTag, "写软复位失败（TMP117 的 SOFT_RESET 在 bit1）");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(kResetDelayMs));

    // ---------- 3. 等芯片内部就绪 ----------
    if (!waitEepromIdle()) {
        return false;
    }

    // ---------- 4. 写工作模式 / 转换时间 / 平均次数，并回读校验 ----------
    if (!configure(kDefaultAverage, kDefaultConversion)) {
        return false;
    }

    // ---------- 5. 等第一份有效读数，跳过 0x8000 ----------
    for (int i = 0; i < kFirstSampleRetries; ++i) {
        int16_t raw = temp::kInvalidRaw;
        if (readRaw(raw) && temp::isValidRaw(raw)) {
            ESP_LOGI(kTag, "就绪：地址 0x%02X，连续转换，%s，更新周期约 %u ms，首个读数 %.2f ℃", m_addr,
                     averageText(m_config), static_cast<unsigned>(cycleTimeMs()),
                     static_cast<double>(temp::rawToCelsius(raw)));
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    ESP_LOGW(kTag, "初始化完成但还没等到有效读数（一直 0x8000）：芯片可能处于关断模式");
    return true;  // 配置已生效，交给采样循环继续等
}

bool Tmp117::configure(Average average, Conversion conversion) {
    const uint16_t wanted = buildConfig(average, conversion);
    if (!writeReg16(kRegConfig, wanted)) {
        ESP_LOGE(kTag, "写配置寄存器失败");
        return false;
    }

    // 只比可读写位：高 4 位是只读状态位（EEPROM_BUSY / DATA_READY / ALERT）
    uint16_t readback = 0;
    if (!readReg16(kRegConfig, readback)) {
        return false;
    }
    if ((readback & kCfgRwMask) != (wanted & kCfgRwMask)) {
        ESP_LOGE(kTag, "配置回读不一致：写入 0x%03X，读回 0x%03X", wanted & kCfgRwMask,
                 readback & kCfgRwMask);
        return false;
    }

    m_config = static_cast<uint16_t>(readback & kCfgRwMask);
    return true;
}

uint32_t Tmp117::cycleTimeMs() const {
    // 单次转换时间（下标 = CONV[2:0]），单位 us
    static const uint32_t kConvUs[8] = {15500, 125000, 250000, 500000,
                                        1000000, 4000000, 8000000, 16000000};
    // 平均次数（下标 = AVG[1:0]）
    static const uint8_t kAvgCount[4] = {1, 8, 32, 64};

    const uint8_t conv = static_cast<uint8_t>((m_config & kCfgConvMask) >> kCfgConvShift);
    const uint8_t avg = static_cast<uint8_t>((m_config & kCfgAvgMask) >> kCfgAvgShift);
    return (kConvUs[conv & 0x7] * kAvgCount[avg & 0x3]) / 1000u;
}

bool Tmp117::readRaw(int16_t& raw, bool* dataReady) {
    uint16_t value = 0;
    if (!readReg16(kRegTempResult, value)) {
        return false;
    }
    raw = static_cast<int16_t>(value);

    if (dataReady != nullptr) {
        uint16_t config = 0;
        if (!readReg16(kRegConfig, config)) {
            return false;
        }
        *dataReady = (config & kCfgDataReady) != 0;
    }
    return true;
}

bool Tmp117::read(Sample& sample) {
    if (!readRaw(sample.raw, &sample.dataReady)) {
        sample.valid = false;
        return false;
    }
    sample.celsius = temp::rawToCelsius(sample.raw);
    sample.valid = temp::isValidRaw(sample.raw) && temp::isPlausibleCelsius(sample.celsius);
    return true;
}

bool Tmp117::readCelsius(float& celsius) {
    Sample sample;
    if (!read(sample) || !sample.valid) {
        return false;
    }
    celsius = sample.celsius;
    return true;
}

}  // namespace hb