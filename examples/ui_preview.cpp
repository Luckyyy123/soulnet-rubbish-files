#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <gdiplus.h>

#include "rf/ui_model.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>



namespace {
constexpr int SnapshotWidth = 1100, SnapshotHeight = 740;
constexpr UINT OpenPreferences = 101, ExitPreview = 102;
constexpr COLORREF Background = RGB(17, 22, 31), Panel = RGB(27, 34, 46);
constexpr COLORREF Text = RGB(232, 238, 246), Muted = RGB(154, 171, 193);
constexpr COLORREF Accent = RGB(111, 190, 255), Border = RGB(48, 61, 79);

template<class T> class GdiObject final {
public:
    explicit GdiObject(T object = nullptr) : object_(object) {}
    ~GdiObject() { if (object_) DeleteObject(object_); }
    GdiObject(const GdiObject&) = delete;
    GdiObject& operator=(const GdiObject&) = delete;
    T Get() const { return object_; }
private:
    T object_;
};
class SelectObjectGuard final {
public:
    SelectObjectGuard(HDC dc, HGDIOBJ object) : dc_(dc), old_(SelectObject(dc, object)) {}
    ~SelectObjectGuard() { if (old_ && old_ != HGDI_ERROR) SelectObject(dc_, old_); }
    SelectObjectGuard(const SelectObjectGuard&) = delete;
    SelectObjectGuard& operator=(const SelectObjectGuard&) = delete;
private:
    HDC dc_;
    HGDIOBJ old_;
};
class MemoryDc final {
public:
    MemoryDc() : dc_(CreateCompatibleDC(nullptr)) {}
    ~MemoryDc() { if (dc_) DeleteDC(dc_); }
    HDC Get() const { return dc_; }
    MemoryDc(const MemoryDc&) = delete;
    MemoryDc& operator=(const MemoryDc&) = delete;
private:
    HDC dc_;
};
class GdiPlusSession final {
public:
    GdiPlusSession() {
        Gdiplus::GdiplusStartupInput input;
        status_ = Gdiplus::GdiplusStartup(&token_, &input, nullptr);
    }
    ~GdiPlusSession() { if (status_ == Gdiplus::Ok) Gdiplus::GdiplusShutdown(token_); }
    bool Ok() const { return status_ == Gdiplus::Ok; }
private:
    ULONG_PTR token_ = 0;
    Gdiplus::Status status_ = Gdiplus::GenericError;
};
struct Fonts {
    GdiObject<HFONT> title{CreateFontW(-28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI")};
    GdiObject<HFONT> body;
    GdiObject<HFONT> banner;
    GdiObject<HFONT> caption{CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI")};
    explicit Fonts(const rf::DisplayPreferences& style)
        : body(CreateFontW(-rf::PreviewFontHeight(style.menu_font_size), 0, 0, 0,
            FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI")),
          banner(CreateFontW(-rf::PreviewFontHeight(style.banner_font_size), 0, 0, 0,
            FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI")) {}
};
struct AppState {
    rf::UiModel model;
    rf::UiInput input;
    std::wstring source = L"Distributed preference defaults (memory only)";
    rf::PreferenceDiagnostics diagnostics;
    bool dashboard = false;
};

void Fill(HDC dc, RECT rect, COLORREF color) {
    GdiObject<HBRUSH> brush(CreateSolidBrush(color));
    FillRect(dc, &rect, brush.Get());
}
void Label(HDC dc, HFONT font, RECT rect, const std::wstring& text,
           COLORREF color = Text, UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) {
    SelectObjectGuard selection(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), -1, &rect, format | DT_NOPREFIX);
}
COLORREF Blend(const rf::Rgba& color) {
    const unsigned int alpha = color.alpha;
    const auto channel = [alpha](unsigned int foreground, unsigned int background) {
        return static_cast<BYTE>((foreground * alpha + background * (255U - alpha)) / 255U);
    };
    return RGB(channel(color.red, Panel & 0xffU), channel(color.green, (Panel >> 8) & 0xffU),
               channel(color.blue, (Panel >> 16) & 0xffU));
}
void Card(HDC dc, RECT rect) {
    Fill(dc, rect, Border);
    InflateRect(&rect, -1, -1);
    Fill(dc, rect, Panel);
}
std::wstring Flags(std::uint32_t flags) {
    wchar_t buffer[32]{};
    swprintf_s(buffer, L"0x%08X", static_cast<unsigned int>(flags));
    return buffer;
}


void PaintDashboard(HDC dc, const RECT& bounds, const AppState& app) {
    const auto frame = app.model.BuildFrame(app.input);
    const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    const int right = width - 26, left = 26, footer = height - 57;
    const int side = width - 354;
    Fonts fonts(frame.style);
    SetBkMode(dc, TRANSPARENT);
    Fill(dc, bounds, Background);
    Fill(dc, RECT{left, 27, left + 4, 70}, Accent);
    Label(dc, fonts.title.Get(), RECT{left + 17, 20, right - 290, 57}, L"rf");
    Label(dc, fonts.caption.Get(), RECT{left + 18, 59, right, 82},
          L"LOCAL UI PREVIEW  /  SAMPLE DATA  /  NEW RENDERER", Muted);
    Card(dc, RECT{right - 275, 24, right, 65});
    Label(dc, fonts.caption.Get(), RECT{right - 259, 25, right - 10, 64},
          L"GAME ADAPTER: UNAVAILABLE", Accent);
    Label(dc, fonts.caption.Get(), RECT{left, 92, right, 115}, app.source, Muted);

    Card(dc, RECT{left, 131, side - 16, 231});
    Label(dc, fonts.caption.Get(), RECT{left + 18, 143, side - 33, 166}, L"BANNER  /  F1", Muted);
    if (frame.state.flags & rf::DisplayBanner) {
        Label(dc, fonts.banner.Get(), RECT{left + 18, 174, side - 33, 212}, frame.banner,
              Blend(frame.style.banner));
    } else {
        Label(dc, fonts.body.Get(), RECT{left + 18, 174, side - 33, 212},
              L"Banner hidden. Press its configured hotkey to show it.", Muted);
    }

    Card(dc, RECT{left, 246, side - 16, 446});
    Label(dc, fonts.caption.Get(), RECT{left + 18, 258, side - 35, 282}, L"PLAYERS  /  F2  /  SAMPLE ROWS", Muted);
    if (frame.state.flags & rf::DisplayPlayers) {
        const int available = side - left - 54;
        const int tab_width = std::max(28, available / 5);
        for (int tab = 0; tab < 5; ++tab) {
            const int x = left + 18 + tab * tab_width;
            const bool selected = frame.state.selected_tab == static_cast<std::uint32_t>(tab);
            Fill(dc, RECT{x, 290, x + tab_width - 5, 319}, selected ? RGB(43, 77, 110) : Background);
            Label(dc, fonts.caption.Get(), RECT{x + 8, 290, x + tab_width - 10, 319},
                  L"[" + std::to_wstring(tab + 1) + L"]", selected ? Accent : Muted);
        }
        int y = 331;
        for (const auto& row : frame.players) {
            if (y + 27 > 431) break;
            Label(dc, fonts.body.Get(), RECT{left + 18, y, side - 34, y + 27}, row.text, Blend(row.color));
            y += 31;
        }
        if (frame.players.empty()) Label(dc, fonts.body.Get(), RECT{left + 18, y, side - 34, y + 28},
                                        L"No sample player rows on this tab.", Muted);
    } else {
        Label(dc, fonts.body.Get(), RECT{left + 18, 303, side - 35, 348},
              L"Player display hidden.", Muted);
    }

    Card(dc, RECT{left, 461, side - 16, footer - 14});
    Label(dc, fonts.caption.Get(), RECT{left + 18, 473, side - 34, 499}, L"EVENT LOG  /  F3", Muted);
    if (frame.state.flags & rf::DisplayEventLog) {
        int y = 510;
        for (const auto& event : frame.events) {
            if (y + 25 > footer - 25) break;
            Label(dc, fonts.caption.Get(), RECT{left + 18, y, side - 34, y + 25}, event);
            y += 27;
        }
    } else {
        Label(dc, fonts.caption.Get(), RECT{left + 18, 511, side - 34, 558},
              L"Hidden by default. F3 reveals the local sample event list.", Muted,
              DT_LEFT | DT_WORDBREAK);
    }

    Card(dc, RECT{side, 131, right, 354});
    Label(dc, fonts.caption.Get(), RECT{side + 18, 143, right - 18, 170}, L"CONFIGURATION", Muted);
    Label(dc, fonts.body.Get(), RECT{side + 18, 182, right - 18, 210},
          L"Display flags: " + Flags(frame.state.flags));
    Label(dc, fonts.caption.Get(), RECT{side + 18, 217, right - 18, 240},
          L"Tab: " + std::to_wstring(frame.state.selected_tab + 1) +
          L"  |  DisplayPort: " + std::to_wstring(frame.style.port));
    Label(dc, fonts.caption.Get(), RECT{side + 18, 243, right - 18, 266},
          L"Font preference: " + (frame.style.font.empty() ? std::wstring(L"(empty)") : frame.style.font), Muted);
    Label(dc, fonts.caption.Get(), RECT{side + 18, 269, right - 18, 292},
          L"Banner / menu size: " + std::to_wstring(frame.style.banner_font_size) + L" / " +
          std::to_wstring(frame.style.menu_font_size), Muted);
    Label(dc, fonts.caption.Get(), RECT{side + 18, 302, right - 18, 338},
          L"Preview uses Segoe UI; file-based font loading is pending.", Muted, DT_LEFT | DT_WORDBREAK);

    Card(dc, RECT{side, 369, right, footer - 14});
    Label(dc, fonts.caption.Get(), RECT{side + 18, 382, right - 18, 407}, L"ADAPTER / NETWORK INFO  /  F4", Muted);
    if (frame.state.flags & rf::DisplayNetStats) {
        Label(dc, fonts.body.Get(), RECT{side + 18, 420, right - 18, 452}, rf::StatusText(frame.adapter.kind), Accent);
        Label(dc, fonts.caption.Get(), RECT{side + 18, 460, right - 18, 520},
              L"No game connection exists. Ping and player flags above are supplied SAMPLE fixtures.",
              Muted, DT_LEFT | DT_WORDBREAK);
    } else {
        Label(dc, fonts.caption.Get(), RECT{side + 18, 424, right - 18, 480},
              L"Info panel hidden. F4 shows the explicit unavailable adapter state.", Muted,
              DT_LEFT | DT_WORDBREAK);
    }
    Label(dc, fonts.caption.Get(), RECT{side + 18, footer - 110, right - 18, footer - 35},
          L"Nothing in this preview demonstrates live protection. F5 has no remote action.", Muted,
          DT_LEFT | DT_WORDBREAK);

    Fill(dc, RECT{left, footer, right, footer + 1}, Border);
    Label(dc, fonts.caption.Get(), RECT{left, footer + 8, right, footer + 30},
          L"F1-F4: default display keys   |   1-5: tabs   |   File > Open preferences: read INI   |   Adapter unavailable", Muted);
    Label(dc, fonts.caption.Get(), RECT{left, footer + 29, right, height - 3},
          L"Custom INI hotkeys replace F1-F4. Runtime toggles are local and are never saved automatically.", Muted);
}



void PaintLayout(HDC dc, const RECT& bounds, const AppState& app) {
    if (app.dashboard) { PaintDashboard(dc, bounds, app); return; }
    const auto frame = app.model.BuildFrame(app.input);
    Fill(dc, bounds, RGB(22, 29, 32));
    SetBkMode(dc, TRANSPARENT);
    const float requested = frame.style.banner_font_size;
    const int pixels = (std::isfinite(requested) && requested >= 8 && requested <= 48)
        ? rf::PreviewFontHeight(requested) : 18;
    GdiObject<HFONT> font(CreateFontW(-pixels, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
        DEFAULT_PITCH, L"Arial"));
    const int step = pixels + 2;
    int y = 6;
    const auto draw = [&](const std::wstring& text, const rf::Rgba& color, int top) {
        RECT area{6, top, bounds.right - 6, top + step};
        RECT shadow = area; OffsetRect(&shadow, 1, 1);
        Label(dc, font.Get(), shadow, text, RGB(0, 0, 0), DT_LEFT | DT_TOP | DT_SINGLELINE);
        
        const auto blend = [&](unsigned c, unsigned b) {
            return static_cast<BYTE>((c * color.alpha + b * (255U-color.alpha))/255U);
        };
        Label(dc, font.Get(), area, text,
            RGB(blend(color.red,22),blend(color.green,29),blend(color.blue,32)),
            DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);
    };
    if (!frame.banner.empty()) { draw(frame.banner, frame.style.banner, y); y += step; }
    for (const auto& row : frame.players) {
        if (y + step > bounds.bottom) break;
        draw(row.text, row.color, y); y += step;
    }
    for (const auto& event : frame.events) {
        if (y + step > bounds.bottom) break;
        draw(event, frame.style.banner, y); y += step;
    }
}

bool Configure(AppState& app, const std::filesystem::path& path, std::wstring& error) {
    auto document = rf::MakeDefaultPreferences();
    if (!path.empty() && !document.Load(path, &error)) return false;
    const auto decoded = rf::DecodePreferences(document);
    rf::UiModel candidate;
    if (!candidate.Configure(decoded.values, &error)) return false;
    app.model = std::move(candidate);
    app.diagnostics = decoded.diagnostics;
    app.source = path.empty() ? L"Distributed preference defaults (memory only)" : L"INI: " + path.wstring();
    app.source += L"  |  Invalid: " + std::to_wstring(decoded.diagnostics.invalid) +
                  L"  |  Narrowed: " + std::to_wstring(decoded.diagnostics.narrowed);
    return true;
}
void InitializeFixtures(AppState& app, const std::wstring& scene) {
    
    app.input.identity = L"rf";
    app.input.version = L"0.1 - By NoNo";
    app.input.clock = scene == L"banner" ? L"01:34:38" : scene == L"connecting" ?
        L"01:36:25" : scene == L"connected" ? L"01:36:47" : L"01:37:32";
    if (scene == L"banner") return;
    app.input.players = {
        {1, rf::UiPlayerActive, L"xx", L"00", 135, 10, 244},
        {2, rf::UiPlayerActive, L"Krafen", L"Krafen", 124, 10, 364},
        {3, rf::UiPlayerActive, L"Doro", L"Lolicon", 142, 10, 153}
    };
    if (scene == L"connecting")
        for (auto& player : app.input.players) player.connecting = true;
    if (scene == L"glitch") app.input.players[0].flags |= rf::UiPlayerGlitch;
}
bool SaveSnapshot(const std::filesystem::path& path, const AppState& app, std::wstring& error) {
    GdiPlusSession session;
    if (!session.Ok()) { error = L"GDI+ initialization failed"; return false; }
    const int width = app.dashboard ? SnapshotWidth : 720;
    const int height = app.dashboard ? SnapshotHeight : 180;
    MemoryDc dc;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    GdiObject<HBITMAP> bitmap(CreateDIBSection(dc.Get(), &info, DIB_RGB_COLORS, &pixels, nullptr, 0));
    if (!dc.Get() || !bitmap.Get() || !pixels) { error = L"Cannot create snapshot drawing surface"; return false; }
    {
        SelectObjectGuard selection(dc.Get(), bitmap.Get());
        PaintLayout(dc.Get(), RECT{0, 0, width, height}, app);
        GdiFlush();
    }
    Gdiplus::Bitmap image(bitmap.Get(), nullptr);
    const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    if (image.GetLastStatus() != Gdiplus::Ok || image.Save(path.c_str(), &png, nullptr) != Gdiplus::Ok) {
        error = L"Cannot save snapshot PNG to the requested path"; return false;
    }
    return true;
}

void ChoosePreferences(HWND window, AppState& app) {
    wchar_t path[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrFilter = L"Preference INI (*.ini)\0*.ini\0All files (*.*)\0*.*\0\0";
    dialog.lpstrTitle = L"Open local preferences (read only)";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&dialog)) {
        std::wstring error;
        if (Configure(app, path, error)) InvalidateRect(window, nullptr, FALSE);
        else MessageBoxW(window, error.c_str(), L"Cannot load preferences", MB_OK | MB_ICONERROR);
    } else if (CommDlgExtendedError() != 0) {
        MessageBoxW(window, L"The file selection dialog failed.", L"Open preferences", MB_OK | MB_ICONERROR);
    }
}
LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        app = static_cast<AppState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    try {
        switch (message) {
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
            limits->ptMinTrackSize = app && app->dashboard ? POINT{1000, 740} : POINT{480, 180};
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_KEYDOWN:
        case WM_KEYUP:
            if (app && wparam <= 255 && app->model.OnKey(static_cast<std::uint16_t>(wparam), message == WM_KEYUP))
                InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_KILLFOCUS:
            if (app) app->model.FocusLost();
            return 0;
        case WM_COMMAND:
            if (LOWORD(wparam) == OpenPreferences && app) ChoosePreferences(window, *app);
            else if (LOWORD(wparam) == ExitPreview) DestroyWindow(window);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            
            struct EndPaintScope {
                HWND window; PAINTSTRUCT* paint;
                ~EndPaintScope() { EndPaint(window, paint); }
            } end{window, &paint};
            RECT rect{};
            GetClientRect(window, &rect);
            if (dc && app) PaintLayout(dc, rect, *app);
            return 0;
        }
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
    } catch (const std::exception&) {
        MessageBoxW(window, L"The local preview could not complete this operation.", L"Preview error", MB_OK | MB_ICONERROR);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
int Run(HINSTANCE instance, int show) {
    int count = 0;
    struct Arguments {
        LPWSTR* values;
        ~Arguments() { if (values) LocalFree(values); }
    } arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
    if (!arguments.values) return 2;
    std::filesystem::path ini, snapshot;
    bool ini_seen = false, snapshot_seen = false, dashboard = false;
    std::wstring scene = L"glitch";
    for (int i = 1; i < count; ++i) {
        const std::wstring argument = arguments.values[i];
        if (argument == L"--ini" && !ini_seen && i + 1 < count) {
            ini_seen = true; ini = arguments.values[++i];
            if (ini.empty()) return 2;
        } else if (argument == L"--snapshot" && !snapshot_seen && i + 1 < count) {
            snapshot_seen = true; snapshot = arguments.values[++i];
            if (snapshot.empty()) return 2;
        } else if (argument == L"--dashboard") {
            dashboard = true;
        } else if (argument == L"--scene" && i + 1 < count) {
            scene = arguments.values[++i];
            if (scene != L"banner" && scene != L"connecting" && scene != L"connected" && scene != L"glitch") return 2;
        } else {
            fwprintf(stderr, L"Usage: rf_ui_preview [--ini PATH] [--snapshot OUTPUT.png] [--scene banner|connecting|connected|glitch] [--dashboard]\n");
            return 2;
        }
    }
    AppState app;
    InitializeFixtures(app, scene);
    app.dashboard = dashboard;
    std::wstring error;
    if (!Configure(app, ini, error)) {
        if (snapshot_seen) fwprintf(stderr, L"%ls\n", error.c_str());
        else MessageBoxW(nullptr, error.c_str(), L"Cannot load preferences", MB_OK | MB_ICONERROR);
        return 3;
    }
    if (ini.empty()) {
        auto preferences = app.model.Settings();
        preferences.game.latency_definition = 100;
        preferences.display.banner = {230, 230, 230, 255};
        preferences.display.latency = {160, 168, 170, 255};
        preferences.display.glitch = {255, 255, 106, 255};
        if (!app.model.Configure(preferences, &error)) return 3;
    }
    if (snapshot_seen) {
        if (SaveSnapshot(snapshot, app, error)) return 0;
        fwprintf(stderr, L"%ls\n", error.c_str());
        return 4;
    }
    constexpr wchar_t ClassName[] = L"rfLocalPreview";
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = WindowProcedure;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = ClassName;
    if (!RegisterClassW(&window_class)) return 5;
    HMENU menu = CreateMenu();
    HMENU file = CreatePopupMenu();
    if (!menu || !file) {
        if (file) DestroyMenu(file);
        if (menu) DestroyMenu(menu);
        return 5;
    }
    AppendMenuW(file, MF_STRING, OpenPreferences, L"&Open preferences... (read only)");
    AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file, MF_STRING, ExitPreview, L"E&xit");
    if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"&File")) {
        DestroyMenu(file); DestroyMenu(menu); return 5;
    }
    RECT size{0, 0, app.dashboard ? SnapshotWidth : 720, app.dashboard ? SnapshotHeight : 180};
    AdjustWindowRectEx(&size, WS_OVERLAPPEDWINDOW, TRUE, 0);
    HWND window = CreateWindowExW(0, ClassName, L"rf - REFERENCE PREVIEW / SAMPLE DATA",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, size.right - size.left,
        size.bottom - size.top, nullptr, menu, instance, &app);
    if (!window) { DestroyMenu(menu); return 5; }
    ShowWindow(window, show);
    MSG message{};
    int result = 0;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return result < 0 ? 6 : static_cast<int>(message.wParam);
}
} 

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    try { return Run(instance, show); }
    catch (const std::exception&) {
        fwprintf(stderr, L"Local preview failed with a C++ exception.\n");
        return 7;
    }
}
