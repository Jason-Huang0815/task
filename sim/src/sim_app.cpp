// Win32 窗口与 PNG 共用仿真夹具的离屏帧缓冲。
#include <windows.h>
#include <windowsx.h>

#include <chrono>
#include <cstdio>
#include <cwchar>

#include "sim_harness.h"

namespace {

sim::Fixture* g_fixture = nullptr;
bool g_mouseDown = false;

void updatePointer(HWND hwnd, LPARAM position) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    if (rect.right <= 0 || rect.bottom <= 0) return;
    g_fixture->pointer(GET_X_LPARAM(position) * sim::kWidth / rect.right,
                       GET_Y_LPARAM(position) * sim::kHeight / rect.bottom,
                       g_mouseDown);
}

void cancelPointer() {
    if (g_mouseDown) {
        g_mouseDown = false;
        g_fixture->cancelPointer();
    }
}

void handleKey(HWND hwnd, WPARAM key) {
    if (key >= '1' && key <= '6') {
        g_fixture->requestNumber(static_cast<int>(key - '0'));
    } else if (key >= VK_NUMPAD1 && key <= VK_NUMPAD6) {
        g_fixture->requestNumber(static_cast<int>(key - VK_NUMPAD0));
    } else {
        using hb::AlertKind;
        using hb::EventType;
        switch (key) {
            case 'L': g_fixture->publish(EventType::KeyLong); break;
            case 'V': g_fixture->publish(EventType::KeyVeryLong); break;
            case 'A': g_fixture->publish(EventType::Alert, 45, AlertKind::Sedentary); break;
            case 'F': g_fixture->publish(EventType::Alert, 0, AlertKind::Fall); break;
            case 'S': g_fixture->addSteps(100); break;
            case VK_ESCAPE: DestroyWindow(hwnd); break;
            default: break;
        }
    }
}

void updateTitle(HWND hwnd) {
    wchar_t title[160];
    std::swprintf(title, 160, L"角色 E · 界面仿真（800×480） 背光 %d%%  当前页 %d",
                  g_fixture->backlight().lastPct, g_fixture->nav().index() + 1);
    SetWindowTextW(hwnd, title);
}

void blit(HWND hwnd, HDC dc) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = sim::kWidth;
    info.bmiHeader.biHeight = -sim::kHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, 0, 0, rect.right, rect.bottom, 0, 0, sim::kWidth, sim::kHeight,
                  g_fixture->pixels(), &info, DIB_RGB_COLORS, SRCCOPY);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            blit(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_KEYDOWN:
            // lParam bit 30 为上次按键状态，过滤按住键时 Windows 的自动重复。
            if (!(lparam & (1L << 30))) handleKey(hwnd, wparam);
            return 0;
        case WM_MOUSEMOVE:
            updatePointer(hwnd, lparam);
            return 0;
        case WM_LBUTTONDOWN:
            g_mouseDown = true;
            SetCapture(hwnd);
            updatePointer(hwnd, lparam);
            return 0;
        case WM_LBUTTONUP:
            if (g_mouseDown) {
                g_mouseDown = false;
                updatePointer(hwnd, lparam);
                ReleaseCapture();
            }
            return 0;
        case WM_CANCELMODE:
            cancelPointer();
            if (GetCapture() == hwnd) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            cancelPointer();
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2 || (argc == 2 &&
        (argv[1][0] < '0' || argv[1][0] > '5' || argv[1][1] != '\0'))) {
        std::printf("用法：ui_sim [起始页 0–5]\n");
        return 2;
    }
    lv_init();
    sim::Fixture fixture;
    if (!fixture.ok()) {
        std::printf("仿真初始化失败：UiBridge::begin 返回 false\n");
        return 1;
    }
    g_fixture = &fixture;
    if (argc == 2) fixture.requestNumber(argv[1][0] - '0' + 1);
    fixture.settle();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));  // IDC_ARROW
    wc.lpszClassName = L"HBUISimWindow";
    if (!RegisterClassExW(&wc)) return 1;

    RECT rect{0, 0, sim::kWidth, sim::kHeight};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"角色 E · 界面仿真（800×480）",
                                  WS_OVERLAPPEDWINDOW, 80, 60, rect.right - rect.left,
                                  rect.bottom - rect.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOW);
    UpdateWindow(window);
    updateTitle(window);
    std::printf("键位：1–6 直达 | L 长按 | V 超长按 | A 久坐提醒 | F 跌倒 | S 步数 | Esc 退出\n");

    using Clock = std::chrono::steady_clock;
    auto last = Clock::now();
    while (true) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const auto now = Clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last);
        if (elapsed.count() > 0) {
            last += elapsed;
            // 断点、挂起恢复时跳过逐帧补算；当前告警仍按真实经过时间到期。
            if (elapsed.count() > 1000) {
                fixture.skipTime(static_cast<uint32_t>(elapsed.count()));
            } else {
                fixture.advance(static_cast<uint32_t>(elapsed.count()));
            }
        } else {
            fixture.step();
        }
        InvalidateRect(window, nullptr, FALSE);
        updateTitle(window);
        Sleep(16);
    }
}
