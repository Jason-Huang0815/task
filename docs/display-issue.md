# 屏幕显示问题交接说明（待上板验证）

## 现象
界面能正常显示出来，但**整幅画面（含顶部状态栏、底部页点）会快速上下抽动/抖动**，
频率约每秒几十次。用同一块屏跑参考工程（正点原子 LVGL 8 例程）完全稳定。

## 已经验证是正常的
- 面板 ID 读出 `0x4384`，800×480，RGB565
- `num_fbs=2`、`bounce_buffer_size_px = 800*10`、`pclk 20 MHz`、像素时序均为正点原子原厂参数
- **彩条测试稳定**：不使用 LVGL，直接往帧缓冲写入 8 条纯色彩条，画面完全不抖
  → 面板在静态画面下能稳定传输。运行 LVGL 时，还需要检查绘制和屏幕读取同时访问 PSRAM 的情况。
- 触摸（GT9xxx，I2C1 38/39）正常
- MPU6050 在 I2C1 上地址 `0x68`，WHO_AM_I = 0x74，50 Hz 采样正常

## 已经试过且无效的方案（都在 `main/ui_port.cpp` 里换过）
1. `esp_lvgl_port` 的 `bb_mode=true` + 60 行分带缓冲 → 抖
2. `avoid_tearing=true`（LVGL 缓冲直接用面板帧缓冲）→ 白屏/花屏
3. LVGL 9 `LV_DISPLAY_RENDER_MODE_DIRECT` + 双帧缓冲 + `draw_bitmap` 切帧 → 抖
4. 同上 + 等一次 VSYNC 再 `flush_ready` → 抖
5. `RENDER_MODE_FULL` + 双帧缓冲 + `draw_bitmap`（最接近参考工程）→ 抖
6. 单帧缓冲 + LVGL 直画 + flush 只 `flush_ready` → 抖
7. 单帧缓冲 + flush 里 `draw_bitmap` 触发缓存写回 → 花屏/颜色错乱
8. 分带 40 行 PARTIAL 模式 + `draw_bitmap(area)` → 花屏
9. `pclk` 降到 12 MHz → 屏失同步，整屏彩色噪点
10. 加大垂直消隐（vbp=700）把帧率压到 13 fps → 屏失同步
11. 关掉 bounce buffer → 花屏

## 当前修复

- `main/ui_port.cpp` 显式使用 RGB565，按面板实际分辨率和每像素 2 字节设置缓冲区大小。首帧从空闲的第二块缓冲开始绘制。
- 双缓冲换帧由 RGB 驱动的 `on_bounce_frame_finish` 通知确认。驱动读完上一帧并切换读取地址后，LVGL 才能重用旧帧缓冲。串口出现「等待 RGB 帧切换超时」时，驱动会在下一个 VSYNC 尝试恢复传输。
- `sdkconfig.defaults` 与老师的参考工程对齐，启用了 `CONFIG_SPIRAM_XIP_FROM_PSRAM`。已有 `sdkconfig` 的开发环境需要在 `menuconfig` 里同步启用此项，或从默认配置重新生成 `sdkconfig`。

在实物上检查表盘静置、滑动切页和 MPU6050 连续采样时的画面。串口应显示「RGB565 双缓冲，等待换帧」，持续运行时留意是否出现换帧超时。

## 参考工程与之前的排查方向
- 参考工程 `D:\DSHcun\ui_health_band`（LVGL 8）在同一块屏上稳定，它的刷屏逻辑在
  `main/APP/lvgl_demo.c` 的 `lv_port_disp_init()` / `lvgl_disp_flush_cb()`：
  LVGL 缓冲 = 面板两块帧缓冲，`disp_drv.full_refresh = 1`，
  flush 里 `esp_lcd_panel_draw_bitmap(panel, x1, y1, x2+1, y2+1, color_map)` 后
  立刻 `lv_disp_flush_ready()`。
- 本项目用的是 LVGL 9.2 + `espressif__esp_lvgl_port` 2.7.2，接口与 LVGL 8 不同。
- 最可疑的方向：LVGL 9 的 display 驱动与这块屏的帧缓冲切换时机对不上，
  可尝试自己实现 flush（不用 esp_lvgl_port 的 RGB 封装），或把 LVGL 降到 v8。
