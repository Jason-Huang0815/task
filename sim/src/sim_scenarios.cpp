// UI 场景回归：不接开发板，把真实界面渲染到内存、逐帧断言并截图。
//
// 与 tests/host 的分工：
//   tests/host/ui_logic_tests  —— 纯 C++（格式化、导航、事件队列），不需要 LVGL
//   sim/ui_sim_tests（本文件） —— 真的建控件、真的走 UiService::tick、真的截图

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>

#include "sim_harness.h"
#include "ui/fonts.h"
#include "ui/palette.h"

namespace {

using hb::ui::PageId;

bool captureFinal(sim::Fixture& fixture, const std::string& name) {
    fixture.settle();
    return fixture.capture(name);
}

void toHome(sim::Fixture& fixture) {
    fixture.ui().dismissAlert();
    fixture.publish(hb::EventType::KeyVeryLong);
    fixture.step();
    fixture.ui().dismissAlert();
    fixture.step();
}

bool hasGlyph(const lv_font_t* font, uint32_t codepoint) {
    if (font == nullptr) {
        return false;
    }
    lv_font_glyph_dsc_t dsc{};
    return lv_font_get_glyph_dsc(font, &dsc, codepoint, 0);
}

int countChildren(lv_obj_t* obj) {
    return obj == nullptr ? 0 : static_cast<int>(lv_obj_get_child_count(obj));
}

// 1. 上电默认落在表盘，且状态栏有 HH:MM
void scenarioBoot(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    checks.expect(fixture.nav().current() == PageId::Watch, "启动后停在表盘页");
    checks.expect(fixture.hasText(":"), "状态栏显示了 HH:MM");
    checks.expect(captureFinal(fixture, "s1_boot_watch"), "截图 s1_boot_watch.png 已写出");
}

// 2. 短按依次切六页，最后回到表盘
void scenarioPaging(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    const PageId expectOrder[] = {PageId::Sport,  PageId::Heart, PageId::Temp,
                                  PageId::Sedentary, PageId::Settings, PageId::Watch};
    bool allMatched = true;
    for (const PageId expected : expectOrder) {
        fixture.publish(hb::EventType::KeyShort);
        fixture.step();
        if (fixture.nav().current() != expected) {
            allMatched = false;
        }
    }
    checks.expect(allMatched, "短按 6 次按 表盘→运动→心率→体温→久坐→设置→表盘 循环");
    checks.expect(fixture.nav().current() == PageId::Watch, "第 6 次短按回到表盘");

    // 逐页留档，便于肉眼复核版面（构图、对齐、留白）
    toHome(fixture);
    const char* names[] = {"s12_sport", "s13_heart", "s14_temp", "s15_sedentary", "s16_settings"};
    for (int i = 0; i < 5; ++i) {
        fixture.publish(hb::EventType::KeyShort);
        fixture.step();
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%s", names[i]);
        checks.expect(captureFinal(fixture, buffer), "截图写出");
    }
    toHome(fixture);
}

// 3. 长按切背光，超长按回表盘
void scenarioKeys(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    fixture.backlight().reset();

    fixture.publish(hb::EventType::KeyLong);
    fixture.step();
    const bool dimmed = fixture.backlight().lastPct == 0;
    fixture.publish(hb::EventType::KeyLong);
    fixture.step();
    const bool restored = fixture.backlight().lastPct > 0;
    checks.expect(fixture.backlight().pctCalls >= 2, "长按调用了 BacklightPort::setPct");
    checks.expect(dimmed, "长按一次把背光调到 0（熄屏）");
    checks.expect(restored, "再长按一次恢复亮度");

    fixture.publish(hb::EventType::KeyShort);
    fixture.publish(hb::EventType::KeyShort);
    fixture.step();
    const bool leftWatch = fixture.nav().current() != PageId::Watch;
    fixture.publish(hb::EventType::KeyVeryLong);
    fixture.step();
    checks.expect(leftWatch, "两次短按已离开表盘");
    checks.expect(fixture.nav().current() == PageId::Watch, "超长按回到表盘");
}

// 4. 久坐提醒：弹窗出现并锁住导航
void scenarioSedentaryAlert(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    // 真实路径：SedentaryService 自己计时，到阈值后 publish Alert（AppController 在真机上就是这么泵的）
    fixture.sedentary().setWorn(true);
    fixture.sedentary().setQuiet(false);
    const int threshold = fixture.ui().snapshot().thresholdMin > 0
                              ? fixture.ui().snapshot().thresholdMin
                              : 45;
    for (int i = 0; i < threshold + 1; ++i) {
        fixture.sedentary().onMinuteTick(static_cast<int64_t>(fixture.nowMs()) * 1000);
        fixture.step();
    }
    const bool dialogShown = countChildren(fixture.ui().dialogLayer()) > 0;
    checks.expect(dialogShown, "久坐到阈值后弹出提醒");
    checks.expect(fixture.nav().locked(), "弹窗期间导航被锁定");

    const PageId before = fixture.nav().current();
    fixture.publish(hb::EventType::KeyShort);
    fixture.step();
    checks.expect(fixture.nav().current() == before, "弹窗期间短按不切页");
    checks.expect(captureFinal(fixture, "s2_sedentary_alert"), "截图 s2_sedentary_alert.png 已写出");
}

// 5. 点“已起身”：弹窗关闭、导航解锁
void scenarioStandUp(sim::Fixture& fixture, sim::Checks& checks) {
    checks.expect(fixture.hasText("已起身"), "弹窗上有“已起身”按钮");
    fixture.settle();
    const bool clicked = fixture.click("已起身");
    checks.expect(clicked, "点到了“已起身”");
    checks.expect(countChildren(fixture.ui().dialogLayer()) == 0, "点“已起身”后弹窗关闭");
    checks.expect(!fixture.nav().locked(), "弹窗关闭后导航解锁");
}

// 6. 再提醒一次，点“稍后 10 分钟”
void scenarioSnooze(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    fixture.publish(hb::EventType::Alert, 45, hb::AlertKind::Sedentary);
    fixture.step();
    checks.expect(countChildren(fixture.ui().dialogLayer()) > 0, "注入 Alert 后弹窗出现");
    fixture.settle();
    const bool clicked = fixture.click("稍后 10 分钟");
    checks.expect(clicked, "点到了“稍后 10 分钟”");
    checks.expect(countChildren(fixture.ui().dialogLayer()) == 0, "点“稍后”后弹窗关闭");
    checks.expect(!fixture.nav().locked(), "稍后之后导航解锁");
}

// 7. 跌倒：15 s 倒计时结束后自动关闭，且不会自己触发求助
void scenarioFallTimeout(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    fixture.publish(hb::EventType::Alert, 45, hb::AlertKind::Sedentary);
    fixture.step();
    fixture.advance(59999);
    checks.expect(fixture.nav().locked(), "59.999 s 时久坐提醒仍打开");
    fixture.advance(1);
    checks.expect(!fixture.nav().locked(), "60.000 s 时久坐提醒自动关闭");
    fixture.publish(hb::EventType::Alert, 45, hb::AlertKind::Sedentary);
    fixture.step();
    fixture.publish(hb::EventType::Alert, 0, hb::AlertKind::Fall);
    fixture.step();
    checks.expect(fixture.hasText("检测到跌倒"), "跌倒提醒覆盖久坐提醒");
    fixture.publish(hb::EventType::Snooze);
    fixture.step();
    checks.expect(fixture.nav().locked(), "久坐稍后事件不能关闭跌倒提醒");
    checks.expect(fixture.hasText("立即求助"), "跌倒弹窗有“立即求助”");
    const uint32_t start = fixture.nowMs();
    checks.expect(captureFinal(fixture, "s3_fall_alert"), "截图 s3_fall_alert.png 已写出");
    fixture.advance(14999 - (fixture.nowMs() - start));
    checks.expect(fixture.nav().locked(), "14.999 s 时跌倒弹窗仍打开");
    fixture.advance(1);
    checks.expect(!fixture.nav().locked(), "15.000 s 时跌倒弹窗自动关闭");
    checks.expect(!fixture.nav().locked(), "自动关闭后导航解锁");
}

// 8. 数据渲染：步数上万也不溢出，未接入的页显示“未启用”
void scenarioModelRender(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    hb::ui::Model model = fixture.ui().snapshot();
    model.steps = 1234;
    model.cadence = 86;
    model.sittingMin = 12;
    model.hrPageEnabled = false;
    model.tempPageEnabled = false;
    fixture.setModel(model);
    // UiService 每秒才刷一次文案，推进 1 s 时钟让它真的重画
    fixture.advance(1000);

    // 让数字滚动自然结束，再截取最终帧并检查文案。
    checks.expect(captureFinal(fixture, "s4_watch_steps"), "截图 s4_watch_steps.png 已写出");
    checks.expect(fixture.hasText("1234"), "表盘步数渲染为 1234");

    fixture.publish(hb::EventType::KeyShort);  // 运动
    fixture.publish(hb::EventType::KeyShort);  // 心率
    fixture.step();
    checks.expect(fixture.nav().current() == PageId::Heart, "已切到心率页");
    checks.expect(fixture.hasText("未启用"), "心率页在未接入时显示“未启用”");
    checks.expect(fixture.hasText("100%"), "换页后状态栏仍在（电量 100%）");
    if (!fixture.hasText("100%")) {
        std::printf("[debug] labels: %s\n", fixture.labels().c_str());
    }
    fixture.step();
    fixture.step();
    fixture.step();
    checks.expect(captureFinal(fixture, "s5_heart_disabled"), "截图 s5_heart_disabled.png 已写出");
}

// 8.5 体温链路：TMP117 读数接进模型后，体温页与表盘都要显示出数字
//     （对应 docs/temp-integration.md；这组断言跑在真实控件上，不接开发板）
void scenarioTempDisplay(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);

    // 模拟 temp_sample.cpp 交上来的一帧：33.40 ℃（贴合实测的皮肤温度），有效
    // 故意不取 36.5：那会和"基线 36.50 ℃"这行文案撞上，断言就失去意义了
    hb::ui::Model model = fixture.ui().snapshot();
    model.tempX100 = 3340;
    model.tempValid = true;
    model.tempPageEnabled = true;
    model.tempBaselineX100 = 3650;
    fixture.setModel(model);
    fixture.advance(1000);

    // 表盘上的"体温"卡片也要跟着变
    checks.expect(fixture.hasText("33.4"), "表盘体温卡片显示 33.4");
    checks.expect(fixture.capture("s6_watch_temp"), "截图 s6_watch_temp.png 已写出");

    // 表盘 → 运动 → 心率 → 体温
    for (int i = 0; i < 3; ++i) {
        fixture.publish(hb::EventType::KeyShort);
        fixture.step();
    }
    checks.expect(fixture.nav().current() == PageId::Temp, "三次短按后停在体温页");
    /* 新版切页带淡入：nav 立刻变，画面要等动画跑完才是体温页。
       不推进时间直接截图，截到的是上一页（曾经踩过：断言全过、图是心率页）。 */
    fixture.advance(400);
    checks.expect(fixture.hasText("33.4"), "体温页大数字显示 33.4");
    checks.expect(fixture.hasText("基线"), "体温页显示了基线行");
    if (!fixture.hasText("33.4")) {
        std::printf("[debug] temp labels: %s\n", fixture.labels().c_str());
    }
    checks.expect(fixture.capture("s7_temp_live"), "截图 s7_temp_live.png 已写出");

    // 传感器掉线（或还没插）：数字回落到 "--"，并出现"未启用"角标
    model = fixture.ui().snapshot();
    model.tempValid = false;
    model.tempPageEnabled = false;
    fixture.setModel(model);
    fixture.advance(1000);
    checks.expect(!fixture.hasText("33.4"), "体温无效后不再显示旧数字");
    checks.expect(fixture.hasText("未启用"), "体温页出现“未启用”角标");
    checks.expect(fixture.capture("s8_temp_disabled"), "截图 s8_temp_disabled.png 已写出");

    toHome(fixture);
}

// 9. 事件风暴：队列满时丢最旧，不崩、不卡死
void scenarioEventStorm(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    const uint32_t before = fixture.ui().droppedEvents();
    for (int i = 0; i < 40; ++i) {
        fixture.publish(hb::EventType::KeyShort);
    }
    fixture.step();
    checks.expect(fixture.ui().droppedEvents() > before, "灌 40 条事件后出现了丢弃计数");
    const int index = fixture.nav().index();
    checks.expect(index >= 0 && index < hb::ui::kPageCount,
                  "事件风暴后界面仍停在合法页面（index " + std::to_string(index) + "）");
}

// 10. 中文字库：界面用到的汉字在字体里都有字形
void scenarioFonts(sim::Fixture& fixture, sim::Checks& checks) {
    toHome(fixture);
    // 先翻到设置页：那里有"主题配色 / 深夜青"等新加的文案
    toHome(fixture);
    for (int i = 0; i < 5; ++i) {
        fixture.publish(hb::EventType::KeyShort);
        fixture.step();
    }
    checks.expect(fixture.nav().current() == PageId::Settings, "字体场景停在设置页");

    const std::string all = fixture.labels();
    int checked = 0;
    int missing = 0;
    for (size_t i = 0; i < all.size();) {
        const unsigned char lead = static_cast<unsigned char>(all[i]);
        uint32_t codepoint = lead;
        size_t step = 1;
        if ((lead & 0x80u) == 0) {
            ++i;
            continue;  // ASCII 不查
        }
        if ((lead & 0xE0u) == 0xC0u && i + 1 < all.size()) {
            codepoint = ((lead & 0x1Fu) << 6u) | (static_cast<unsigned char>(all[i + 1]) & 0x3Fu);
            step = 2;
        } else if ((lead & 0xF0u) == 0xE0u && i + 2 < all.size()) {
            codepoint = ((lead & 0x0Fu) << 12u) |
                        ((static_cast<unsigned char>(all[i + 1]) & 0x3Fu) << 6u) |
                        (static_cast<unsigned char>(all[i + 2]) & 0x3Fu);
            step = 3;
        } else {
            ++i;
            continue;
        }
        i += step;
        ++checked;
        if (!hasGlyph(hb::ui::bodyFont(), codepoint) &&
            !hasGlyph(hb::ui::textFont(), codepoint) && !hasGlyph(hb::ui::titleFont(), codepoint)) {
            ++missing;
        }
    }
    checks.expect(checked > 0, "界面上确实有中文字符待检查");
    checks.expect(missing == 0, "界面中文全部有字形（缺失 " + std::to_string(missing) + " 个）");
    checks.expect(captureFinal(fixture, "s6_font_panel"), "截图 s6_font_panel.png 已写出");
    toHome(fixture);
}


// 11. 调色板：五套预设逐套切换，截图留档，最后回到默认深色
void scenarioPalette(sim::Fixture& fixture, sim::Checks& checks) {
    using hb::ui::PaletteId;
    toHome(fixture);
    const PaletteId order[] = {PaletteId::Midnight, PaletteId::Morandi, PaletteId::Cyber,
                               PaletteId::Forest, PaletteId::Sand, PaletteId::Naiwa};
    const char* files[] = {"s7_palette_midnight", "s8_palette_morandi", "s9_palette_cyber",
                           "s10_palette_forest", "s11_palette_sand", "s17_palette_naiwa"};
    bool allApplied = true;
    for (int i = 0; i < 6; ++i) {
        if (hb::ui::currentPaletteId() != order[i]) {
            fixture.ui().applyPalette(order[i]);
            fixture.step();
        }
        checks.expect(captureFinal(fixture, files[i]),
                      std::string("截图 ") + files[i] + ".png 已写出");
        allApplied &= hb::ui::currentPaletteId() == order[i];
    }
    checks.expect(allApplied, "六套调色板都能切换成功");
    fixture.ui().applyPalette(PaletteId::Sand);
    fixture.settle();
    if (!fixture.hasText("现在")) {
        std::printf("[debug] palette labels: %s\n", fixture.labels().c_str());
    }
    checks.expect(fixture.hasText("现在"), "换肤后页面文案仍在（界面被正确重建）");

    // 浅色主题下卡片底色必须与深色不同，否则说明换肤只改了常量没重建成控件
    const uint32_t sandCard = hb::ui::currentPalette().card;
    checks.expect(sandCard != 0x152238u, "浅色主题的卡片色与默认深色不同");

    fixture.ui().applyPalette(PaletteId::Midnight);
    fixture.step();
    checks.expect(hb::ui::currentPaletteId() == PaletteId::Midnight, "换肤可回到默认配色");
    fixture.requestNumber(6);
    fixture.settle();
    checks.expect(fixture.click("奶娃"), "设置页可用指针点选奶娃");
    fixture.settle();
    checks.expect(hb::ui::currentPaletteId() == PaletteId::Naiwa &&
                      fixture.nav().current() == PageId::Settings,
                  "换肤保留设置页且实际应用奶娃配色");
    checks.expect(captureFinal(fixture, "s19_naiwa_settings"), "已保存奶娃主题选择截图");
    fixture.ui().applyPalette(PaletteId::Midnight);
    fixture.settle();
}

// 编码器使用无压缩 deflate 块。还原扫描行，逐像素对照窗口使用的 BGRA 缓冲。
bool pngMatchesFrame(const std::string& name, const uint8_t* frame) {
    std::ifstream input(sim::outputDir() + "/" + name + ".png", std::ios::binary);
    const std::vector<uint8_t> png{std::istreambuf_iterator<char>(input), {}};
    const uint8_t signature[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    const auto be32 = [&png](size_t offset) {
        return (uint32_t(png[offset]) << 24) | (uint32_t(png[offset + 1]) << 16) |
               (uint32_t(png[offset + 2]) << 8) | png[offset + 3];
    };
    if (png.size() < 45 || std::memcmp(png.data(), signature, sizeof(signature)) != 0 ||
        be32(8) != 13 || std::memcmp(png.data() + 12, "IHDR", 4) != 0 ||
        be32(16) != sim::kWidth || be32(20) != sim::kHeight || png[24] != 8 || png[25] != 6 ||
        std::memcmp(png.data() + 37, "IDAT", 4) != 0) return false;
    const size_t compressed = be32(33);
    if (compressed < 11 || compressed > png.size() - 45) return false;
    const size_t end = 41 + compressed - 4;
    std::vector<uint8_t> rows;
    bool last = false;
    size_t offset = 43;
    while (!last && end - offset >= 5) {
        const uint8_t kind = png[offset];
        const size_t len = png[offset + 1] | (size_t(png[offset + 2]) << 8);
        const size_t inv = png[offset + 3] | (size_t(png[offset + 4]) << 8);
        offset += 5;
        if (kind > 1 || (len ^ inv) != 0xffff || len > end - offset) return false;
        last = kind == 1;
        rows.insert(rows.end(), png.data() + offset, png.data() + offset + len);
        offset += len;
    }
    if (!last || offset != end || rows.size() != size_t(sim::kHeight) * (1 + 4 * sim::kWidth))
        return false;
    size_t n = 0;
    bool nonUniform = false;
    for (int y = 0; y < sim::kHeight; ++y) {
        if (rows[n++] != 0) return false;
        for (int x = 0; x < sim::kWidth; ++x) {
            const uint8_t* pixel = frame + 4 * (y * sim::kWidth + x);
            if (rows[n++] != pixel[2] || rows[n++] != pixel[1] || rows[n++] != pixel[0] ||
                rows[n++] != 255) return false;
            nonUniform |= std::memcmp(pixel, frame, 3) != 0;
        }
    }
    return nonUniform;
}

void scenarioFixture(sim::Fixture& fixture, sim::Checks& checks) {
    const int order[] = {6, 2, 5, 1, 4, 3};
    bool matched = true;
    for (const int number : order) {
        fixture.requestNumber(number);
        fixture.step();
        matched &= fixture.nav().index() == number - 1;
    }
    checks.expect(matched, "1–6 任意顺序直达对应页");
    fixture.requestNumber(0);
    fixture.requestNumber(7);
    fixture.step();
    checks.expect(fixture.nav().current() == PageId::Heart, "忽略越界数字");
    fixture.settle();
    checks.expect(lv_display_get_screen_prev(fixture.display()) == nullptr,
                  "推进统一时钟后切页动画自然结束");

    const auto sample = [&fixture](int x, int y) {
        const auto* p = fixture.pixels() + 4 * (y * sim::kWidth + x);
        return static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[0];
    };
    const uint32_t outsideBefore = sample(35, 400);
    const uint32_t insideBefore = sample(400, 250);
    fixture.publish(hb::EventType::Alert, 0, hb::AlertKind::Fall);
    fixture.step();
    fixture.requestNumber(1);
    fixture.settle();
    checks.expect(fixture.nav().locked() && fixture.nav().current() == PageId::Heart,
                  "告警锁定时数字键不能切页");
    const uint32_t outsideAlert = sample(35, 400);
    const uint32_t insideAlert = sample(400, 250);
    checks.expect(outsideBefore != outsideAlert, "告警遮罩改变卡片外的页面像素");
    checks.expect(insideBefore != insideAlert && insideAlert != outsideAlert,
                  "告警卡片内部像素与遮罩区有区别");
    const uint32_t time = fixture.nowMs();
    const uint32_t tick = lv_tick_get();
    const auto* pixels = fixture.pixels();
    const std::vector<uint8_t> before(pixels, pixels + 4 * sim::kWidth * sim::kHeight);
    const bool captured = fixture.capture("s18_same_frame");
    checks.expect(captured && pngMatchesFrame("s18_same_frame", before.data()),
                  "PNG 的每个 RGB 像素等于窗口帧缓冲，且画面非纯色");
    checks.expect(time == fixture.nowMs() && tick == lv_tick_get() &&
                      std::memcmp(pixels, before.data(), before.size()) == 0,
                  "截图不会推进时钟或修改 framebuffer");
    fixture.advance(1000);
    checks.expect(fixture.nowMs() - time == 1000 && lv_tick_get() - tick == 1000,
                  "业务与 LVGL 时钟同时推进 1000 ms");
    toHome(fixture);
    fixture.clearModelOverride();
    fixture.addSteps(100);
    fixture.settings().brightness = 42;
    fixture.step();
    const auto model = fixture.ui().snapshot();
    checks.expect(model.steps == 100 && model.distanceM == 70 && model.kcal == 3 &&
                      model.sevenDay[6] == 100 && model.brightness == 42,
                  "模拟步数及派生数据更新，同时保留实时设置");
}

}  // namespace

int main() {
    lv_init();

    sim::Fixture fixture;
    if (!fixture.ok()) {
        std::printf("FATAL: 界面初始化失败（lv_display / UiBridge::begin）\n");
        return 2;
    }

    sim::Checks checks;
    scenarioBoot(fixture, checks);
    scenarioPaging(fixture, checks);
    scenarioKeys(fixture, checks);
    scenarioSedentaryAlert(fixture, checks);
    scenarioStandUp(fixture, checks);
    scenarioSnooze(fixture, checks);
    scenarioFallTimeout(fixture, checks);
    scenarioModelRender(fixture, checks);
    scenarioTempDisplay(fixture, checks);
    scenarioEventStorm(fixture, checks);
    scenarioPalette(fixture, checks);
    scenarioFonts(fixture, checks);
    scenarioFixture(fixture, checks);

    checks.dump("UI SIM");
    const int cases = 12;
    if (checks.failed() == 0) {
        std::printf("ALL UI SIM TESTS PASSED (%d cases, 0 failed)\n", cases);
        std::printf("截图目录: %s\n", sim::outputDir().c_str());
        return 0;
    }
    std::printf("UI SIM FAILED (%d checks, %d failed)\n", checks.total(), checks.failed());
    return 1;
}
