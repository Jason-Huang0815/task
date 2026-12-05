// 体温链路的纯逻辑测试：换算常数 + 滑动平均/迟滞。
// 这三样都不依赖 ESP-IDF，所以能在主机上秒级回归（对应 ADR-001 / ADR-006）。

#include "common/temp_scale.h"
#include "framework.h"
#include "service/temp_service.h"

using namespace hb;

TEST_CASE(temp_scale_matches_datasheet) {
    // 心算锚点来自传感器资料 38_tmp117《接线与验证说明》6.1 节：
    // 25 ℃ ≈ 3200，100 ℃ = 12800，-55 ℃ = -7040
    CHECK_EQ(temp::celsiusToRaw(25.0f), 3200);
    CHECK_EQ(temp::celsiusToRaw(100.0f), 12800);
    CHECK_EQ(temp::celsiusToRaw(-55.0f), -7040);
    CHECK_EQ(temp::celsiusToRaw(0.0f), 0);

    // 3200 × 0.0078125 = 25.0
    const float celsius = temp::rawToCelsius(3200);
    CHECK(celsius > 24.99f);
    CHECK(celsius < 25.01f);

    // 0x8000 是"尚未完成转换"，绝不能当 -256 ℃ 用
    CHECK_EQ(temp::kInvalidRaw, static_cast<int16_t>(-32768));
    CHECK(!temp::isValidRaw(temp::kInvalidRaw));
    CHECK(temp::isValidRaw(3200));
}

TEST_CASE(temp_x100_rounds_to_nearest) {
    CHECK_EQ(temp::celsiusToX100(25.3828125f), 2538);
    CHECK_EQ(temp::celsiusToX100(36.5f), 3650);
    CHECK_EQ(temp::celsiusToX100(33.4f), 3340);
    CHECK_EQ(temp::celsiusToX100(-0.001f), 0);
    CHECK_EQ(temp::celsiusToX100(-0.5f), -50);
}

TEST_CASE(temp_service_starts_invalid_then_averages) {
    TempService service;
    CHECK(!service.valid());
    CHECK_EQ(service.sampleCount(), 0);

    for (int i = 0; i < TempService::kWindow; ++i) {
        service.push(25.0f, true);
    }
    CHECK(service.valid());
    CHECK_EQ(service.sampleCount(), TempService::kWindow);
    CHECK_EQ(service.celsiusX100(), 2500);

    // 窗口是环形的：滚满 5 个样本才整体变成 26.0 ℃
    service.push(26.0f, true);
    CHECK(service.celsiusX100() > 2500);
    CHECK(service.celsiusX100() < 2600);
    for (int i = 0; i < TempService::kWindow - 1; ++i) {
        service.push(26.0f, true);
    }
    CHECK_EQ(service.celsiusX100(), 2600);
}

TEST_CASE(temp_service_tolerates_single_bad_read) {
    TempService service;
    for (int i = 0; i < TempService::kWindow; ++i) {
        service.push(33.4f, true);
    }
    CHECK_EQ(service.celsiusX100(), 3340);

    // 偶发一次 I2C 失败：屏幕不该立刻变 "--"
    service.push(0.0f, false);
    CHECK(service.valid());
    CHECK_EQ(service.celsiusX100(), 3340);

    // 连续 kBadLimit 次才判无效
    service.push(0.0f, false);
    CHECK(service.valid());
    service.push(0.0f, false);
    CHECK(!service.valid());
}

TEST_CASE(temp_service_rejects_implausible_reading) {
    TempService service;

    // 0x8000 若被误换算，会得到 -256 ℃ —— 必须挡掉
    service.push(-256.0f, true);
    CHECK(!service.valid());

    // 量程外也挡掉
    service.push(200.0f, true);
    CHECK(!service.valid());

    // 恢复正常读数后重新变有效
    service.push(33.4f, true);
    CHECK(service.valid());
    CHECK_EQ(service.celsiusX100(), 3340);
}

TEST_CASE(temp_service_reset_clears_everything) {
    TempService service;
    for (int i = 0; i < TempService::kWindow; ++i) {
        service.push(30.0f, true);
    }
    CHECK(service.valid());

    service.reset();
    CHECK(!service.valid());
    CHECK_EQ(service.sampleCount(), 0);
    CHECK_EQ(service.celsiusX100(), 0);
}