# 屏幕显示问题复盘与修复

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

## 已经试过且无效的方案（历史尝试；当时没有正确的换帧握手）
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

## 当前修复（恢复换帧握手）

`main/ui_port.cpp` 使用 2cfa80a / b085d8e 的真机验证版本：

- LVGL 使用面板自己的两块帧缓冲 `fb1`/`fb0` 做 `RENDER_MODE_FULL` 双缓冲。RGB 驱动上电先读 `fb0`，所以 LVGL 首帧画在 `fb1`，之后两块交替。
- flush 不再 `memcpy` 整屏到某块固定展板，而是把 LVGL 刚画完的 `px_map` 直接交给 `esp_lcd_panel_draw_bitmap()`。
- 提交后等 `on_bounce_frame_finish` 回调给信号量：它表示驱动已经读完旧帧并切到本次提交的帧。等到之前不能 `lv_display_flush_ready()`，否则 LVGL 会重画 DMA 正在读的缓冲，画面就上下抽。
- 等待超过 100 ms 会打印「等待 RGB 帧切换超时」并请求 `esp_lcd_rgb_panel_restart()`；正常运行**不应**出现这条日志。
- LVGL port task 栈 8192，并固定到面板中断所在核（`xPortGetCoreID()`），避免另一核把旧通知清掉后新通知才到导致周期性等超时。
- `sdkconfig.defaults` 已启用 `CONFIG_SPIRAM_XIP_FROM_PSRAM`（b085d8e 真机验证时也为开启）。

启动日志应出现 `RGB565 双缓冲，等待换帧: 画 fb1=… / 次 fb0=…`。如果又看到 `方案A画展分家`，说明换成抖动的版本了。

### 为什么“画展分家”必抖

它让 LVGL 永远画 `fb0`，然后 `memcpy` 768 KB 到 `fb1`，再 `draw_bitmap(fb1)`。在 bounce buffer 模式下，`draw_bitmap(fb1)` 只是把 `cur_fb_index` 改成 1，RGB DMA 要到下一帧边界才切过去；而此刻 DMA 正在读的仍是 `fb1`。CPU 在 DMA 扫描期间直接覆盖 `fb1`，整屏就会抽动。`num_fbs=2` 本来给两块缓冲交替用，固定展板反而绕开了安全换帧。

## 真机验证记录

`b085d8e` 的提交说明记录：恢复换帧握手后，在 COM9 上启动日志出现「RGB565 双缓冲，等待换帧」，约 4 次/秒刷屏，全程没有「帧切换超时」，用户确认屏幕不再抖动。那次真机验证的代码就是现在恢复的 flush / 双缓冲 / 回调 / 同核逻辑；马达、步数、免打扰等后续功能不参与显示换帧。

## 复盘：这个修复曾被合并覆盖

| 提交 | `main/ui_port.cpp` 里的换帧握手 |
| --- | --- |
| `2cfa80a` display device step count and synchronize RGB buffer swaps | 有：信号量 + `on_bounce_frame_finish` + 超时重启 |
| `1df6372` 方案A画展分家 | 无：memcpy 到固定展板 |
| `c1be1d9` 合并 PR #6 | 被方案 A 整体覆盖，握手丢失 |
| `b085d8e` 找回换帧握手 | 恢复并真机确认抖动消失 |
| 当前分支后续的 `104083a` / `4fac1a9` | 又带回方案 A；本次再次恢复握手 |

改完 `ui_port.cpp` 或做完合并后必查：

1. 启动日志必须出现 `RGB565 双缓冲，等待换帧`；
2. 运行中不应周期出现 `等待 RGB 帧切换超时`；
3. `main/ui_port.cpp` 里应能搜到 `on_bounce_frame_finish`、`xSemaphoreTake(g_frame_done`；
4. 不要用「画展分家」版覆盖；它没有换帧同步，抖动必回。

## 参考工程与之前的排查方向
- 参考工程 `D:\DSHcun\ui_health_band`（LVGL 8）在同一块屏上稳定，它的刷屏逻辑在
  `main/APP/lvgl_demo.c` 的 `lv_port_disp_init()` / `lvgl_disp_flush_cb()`：
  LVGL 缓冲 = 面板两块帧缓冲，`disp_drv.full_refresh = 1`，
  flush 里 `esp_lcd_panel_draw_bitmap(panel, x1, y1, x2+1, y2+1, color_map)` 后
  立刻 `lv_disp_flush_ready()`。
- 本项目用的是 LVGL 9.2 + `espressif__esp_lvgl_port` 2.7.2，接口与 LVGL 8 不同；最终验证过的解法是上面的换帧握手，不需要降 LVGL 8。
