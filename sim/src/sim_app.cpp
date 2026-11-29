// 交互式仿真窗口：自己开一个 Win32 窗口，把 LVGL 离屏帧缓冲直接贴上去。
//
// 不用 LVGL 自带的 lv_windows_create_display：那条路在 LVGL 9.2 上要求后端
// 自己分配的 draw buffer，宿主程序拿不到时序，容易出现 "No draw buffer" 白屏。
// 这里复用测试用的离屏 display，渲染完就用 StretchDIBits 贴到窗口，行为确定。

#include <windows.h>
#include <windowsx.h>

#include <cstdio>
#include <cstring>

#include "sim_harness.h"

namespace {

sim::Fixture* g_fixture = nullptr;
HWND g_window = nullptr;
bool g_running = true;

// 前一次按键状态，用来做“按下沿”判定，避免一次按键触发很多次。
bool g_keyDown[256] = {false};

// 鼠标状态：窗口可能被缩放，读进来的是客户区像素，读取回调里再映射回 800×480。
int g_mouseX = 0;
int g_mouseY = 0;
bool g_mouseDown = false;

void mapToLvgl(HWND hwnd, int x, int y, int* outX, int* outY) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right > 0 ? rc.right : sim::kWidth;
    const int h = rc.bottom > 0 ? rc.bottom : sim::kHeight;
    *outX = x * sim::kWidth / w;
    *outY = y * sim::kHeight / h;
}

void readMouse(lv_indev_t* indev, lv_indev_data_t* data) {
    data->point.x = static_cast<int32_t>(g_mouseX);
    data->point.y = static_cast<int32_t>(g_mouseY);
    data->state = g_mouseDown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    (void)indev;
}

bool pressedEdge(int vk) {
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = down && !g_keyDown[vk & 0xFF];
    g_keyDown[vk & 0xFF] = down;
    return edge;
}

void publish(hb::EventType type, int32_t value = 0, hb::AlertKind alert = hb::AlertKind::None) {
    hb::Event event{};
    event.type = type;
    event.value = value;
    event.alert = alert;
    g_fixture->bus().publish(event);
}

void updateTitle() {
    if (!g_window) return;
    const int pct = g_fixture->backlight().lastPct;
    wchar_t title[160];
    swprintf(title, 160, L"角色 E · 界面仿真（800×480） 背光 %d%%  当前页 %d",
             pct, static_cast<int>(g_fixture->nav().current()));
    SetWindowTextW(g_window, title);
}

void blit(HDC dc) {
    const uint8_t* pixels = g_fixture->pixels();
    if (!pixels) return;

    BITMAPINFO info;
    std::memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = sim::kWidth;
    info.bmiHeader.biHeight = -sim::kHeight;  // 负数 = 从上往下写
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, 0, 0, sim::kWidth, sim::kHeight, 0, 0, sim::kWidth, sim::kHeight,
                  pixels, &info, DIB_RGB_COLORS, SRCCOPY);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            blit(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int x = 0;
            int y = 0;
            mapToLvgl(hwnd, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), &x, &y);
            g_mouseX = x;
            g_mouseY = y;
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int x = 0;
            int y = 0;
            mapToLvgl(hwnd, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), &x, &y);
            g_mouseX = x;
            g_mouseY = y;
            g_mouseDown = true;
            SetCapture(hwnd);
            return 0;
        }
        case WM_LBUTTONUP: {
            int x = 0;
            int y = 0;
            mapToLvgl(hwnd, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), &x, &y);
            g_mouseX = x;
            g_mouseY = y;
            g_mouseDown = false;
            ReleaseCapture();
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;  // 背景由 blit 全量覆盖，避免闪烁
        case WM_CLOSE:
            g_running = false;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_running = false;
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

int main(int argc, char** argv) {
    lv_init();

    sim::Fixture fixture;
    if (!fixture.ok()) {
        std::printf("仿真初始化失败：UiBridge::begin 返回 false\n");
        return 1;
    }
    g_fixture = &fixture;

    // 可选参数：起始页序号（0–5），便于逐页截图与手工复核。
    if (argc > 1) {
        const int target = std::atoi(argv[1]);
        for (int i = 0; i < target; ++i) {
            fixture.publish(hb::EventType::KeyShort);
            fixture.step();
        }
    }

    // 鼠标/触摸：用 LVGL 自己的 indev，页面里的按钮回调、弹窗点击都走真实链路。
    lv_indev_t* pointer = lv_indev_create();
    if (pointer != nullptr) {
        lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(pointer, &readMouse);
        lv_indev_set_display(pointer, fixture.display());
    }

    WNDCLASSEXW wc;
    std::memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));  // IDC_ARROW
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"HBUISimWindow";
    if (!RegisterClassExW(&wc)) {
        std::printf("RegisterClassExW 失败\n");
        return 1;
    }

    RECT rect{0, 0, sim::kWidth, sim::kHeight};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    g_window = CreateWindowExW(0, L"HBUISimWindow", L"角色 E · 界面仿真（800×480）",
                               WS_OVERLAPPEDWINDOW, 80, 60,
                               rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    if (!g_window) {
        std::printf("CreateWindowExW 失败\n");
        return 1;
    }
    ShowWindow(g_window, SW_SHOW);
    UpdateWindow(g_window);

    std::printf("窗口已打开。键位：1-6 切页 | L 长按 | V 超长按 | A 久坐提醒 | F 跌倒 | S 步数 | Esc 退出\n");
    updateTitle();

    int stepCount = 0;
    while (g_running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;

        const bool focused = GetForegroundWindow() == g_window;
        if (focused) {
        for (int vk = '1'; vk <= '6'; ++vk) {
            if (pressedEdge(vk)) publish(hb::EventType::KeyShort, vk - '0');
        }
        if (pressedEdge('L')) publish(hb::EventType::KeyLong);
        if (pressedEdge('V')) publish(hb::EventType::KeyVeryLong);
        if (pressedEdge('A')) publish(hb::EventType::Alert, 45, hb::AlertKind::Sedentary);
        if (pressedEdge('F')) publish(hb::EventType::Alert, 0, hb::AlertKind::Fall);
        if (pressedEdge('S')) {
            // 步数 +100：走 Fixture 的"模型覆盖"通道，否则会被 UiBridge::tick 的
            // buildModel() 立刻覆盖回 0（旧版这里的 bug）。
            hb::ui::Model model = fixture.ui().snapshot();
            model.steps = static_cast<uint16_t>(model.steps + 100);
            fixture.setModel(model);
        }
        }
        if (pressedEdge(VK_ESCAPE)) {
            g_running = false;
            DestroyWindow(g_window);
            break;
        }

        fixture.step();
        lv_timer_handler();
        InvalidateRect(g_window, nullptr, FALSE);

        if ((++stepCount % 10) == 0) updateTitle();
        Sleep(16);
    }

    return 0;
}
