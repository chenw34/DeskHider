#include <windows.h>
#include <shellapi.h>

#include <string>

namespace {

constexpr wchar_t kFixtureClass[] = L"DeskHiderFixtureWnd";

HWND CreateFixtureWindow(HINSTANCE inst, int x, int y, int w, int h, const wchar_t* title) {
    return CreateWindowExW(WS_EX_TOPMOST, kFixtureClass, title, WS_POPUP | WS_VISIBLE, x, y, w, h, nullptr, nullptr,
                           inst, nullptr);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring mode = argc > 1 ? argv[1] : L"fullscreen";
    if (argv) LocalFree(argv);

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kFixtureClass;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc)) return 1;

    if (mode == L"fullscreen" || mode == L"maximized") {
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
        const RECT& r = mi.rcMonitor;
        HWND hwnd = CreateFixtureWindow(inst, r.left, r.top, r.right - r.left, r.bottom - r.top, L"DeskHider Fixture");
        if (!hwnd) return 2;
        if (mode == L"maximized") {
            SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
            SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            ShowWindow(hwnd, SW_SHOWMAXIMIZED);
        }
    } else if (mode == L"covered") {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int mid = (work.left + work.right) / 2;
        if (!CreateFixtureWindow(inst, work.left, work.top, mid - work.left, work.bottom - work.top,
                                 L"DeskHider Fixture Left"))
            return 3;
        if (!CreateFixtureWindow(inst, mid, work.top, work.right - mid, work.bottom - work.top,
                                 L"DeskHider Fixture Right"))
            return 4;
    } else {
        return 5;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
