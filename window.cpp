#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include "i18n.h"
#include "trainer.h"

#include <array>
#include <string>
#include <iomanip>
#include <sstream>
#include <string_view>
#include <thread>

namespace {
using namespace Gdiplus;
constexpr int width = 644;
constexpr int height = 408;
constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr UINT completed = WM_APP + 1;
constexpr UINT autoCompleted = WM_APP + 2;
constexpr UINT_PTR oracleTimer = 1;
constexpr COLORREF background = RGB(25, 21, 18);
constexpr COLORREF inputColor = RGB(29, 23, 19);
constexpr COLORREF ivory = RGB(255, 242, 222);
constexpr COLORREF muted = RGB(199, 178, 158);
constexpr COLORREF gold = RGB(255, 194, 127);
constexpr COLORREF mint = RGB(185, 226, 174);
constexpr COLORREF coral = RGB(250, 156, 148);
constexpr std::array<COLORREF, 5> outcomeColors{
    RGB(255, 132, 138), RGB(255, 176, 111), muted, mint, gold
};
constexpr int inputId = 101;
constexpr int readId = 102;
constexpr int writeId = IDOK;
constexpr int chargesId = 103;
constexpr int predictionId = 104;
constexpr int autoOracleId = 105;
constexpr int damageReductionId = 106;
constexpr int languageId = 107;
constexpr std::array damageLevels{0, 25, 50, 75, 100};
constexpr const wchar_t* outcomes[] = {L"毁坏", L"损伤", L"维持", L"成功", L"大成功"};

void rounded(Graphics& graphics, Brush& brush, const RectF& bounds, REAL radius,
             Pen* border = nullptr) {
    const REAL d = radius * 2;
    const REAL r = bounds.GetRight() - d;
    const REAL b = bounds.GetBottom() - d;
    GraphicsPath shape;
    shape.AddArc(bounds.X, bounds.Y, d, d, 180, 90);
    shape.AddArc(r, bounds.Y, d, d, 270, 90);
    shape.AddArc(r, b, d, d, 0, 90);
    shape.AddArc(bounds.X, b, d, d, 90, 90);
    shape.CloseFigure();
    graphics.FillPath(&brush, &shape);
    if (border) graphics.DrawPath(border, &shape);
}

std::wstring grouped(double number) {
    std::wostringstream formatted;
    formatted << std::fixed << std::setprecision(2) << number;
    std::wstring text = formatted.str();
    const size_t decimal = text.find(L'.');
    if (decimal == std::wstring::npos) return text;
    while (text.back() == L'0') text.pop_back();
    if (text.back() == L'.') text.pop_back();
    const size_t first = number < 0 ? 1 : 0;
    for (size_t pos = decimal; pos > first + 3;) {
        pos -= 3;
        text.insert(pos, 1, L',');
    }
    return text;
}

WNDPROC buttonProc = nullptr;
HWND hoveredButton = nullptr;

LRESULT CALLBACK handleButton(HWND button, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_MOUSEMOVE && hoveredButton != button) {
        const HWND previous = hoveredButton;
        hoveredButton = button;
        if (previous) InvalidateRect(previous, nullptr, FALSE);
        InvalidateRect(button, nullptr, FALSE);
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, button, 0};
        TrackMouseEvent(&track);
    } else if (message == WM_MOUSELEAVE && hoveredButton == button) {
        hoveredButton = nullptr;
        InvalidateRect(button, nullptr, FALSE);
    }
    return CallWindowProcW(buttonProc, button, message, wparam, lparam);
}

struct Window {
    HWND hwnd = nullptr;
    HWND language = nullptr;
    HWND edit = nullptr;
    HWND refresh = nullptr;
    HWND apply = nullptr;
    HWND refill = nullptr;
    HWND predict = nullptr;
    HWND autoOracle = nullptr;
    HWND damageReduction = nullptr;
    UINT dpi = 96;
    HBRUSH editBrush = CreateSolidBrush(inputColor);
    HFONT label = nullptr;
    HFONT title = nullptr;
    HFONT digits = nullptr;
    HFONT compactDigits = nullptr;
    HFONT outcomeFont = nullptr;
    HFONT smallFont = nullptr;
    std::thread worker;
    CashResult result;
    OracleState oracle;
    OracleWatch watch;
    std::atomic_bool automatic{false};
    ULONGLONG nextAutoPoll = 0;
    std::wstring error;
    std::wstring pollError;
    std::wstring balance = L"—";
    std::wstring status = L"正在连接游戏…";
    std::wstring statusSuffix;
    COLORREF statusColor = gold;
    bool writing = false;
    bool busy = false;
    bool autoPolling = false;
    int queuedAction = 0;

    ~Window() {
        if (worker.joinable()) worker.join();
        DeleteObject(editBrush);
        for (HFONT font : {label, title, digits, compactDigits, outcomeFont, smallFont}) DeleteObject(font);
    }

    int px(int value) const { return MulDiv(value, static_cast<int>(dpi), 96); }

    void redraw(int x, int y, int right, int bottom) const {
        const RECT bounds{px(x), px(y), px(right), px(bottom)};
        InvalidateRect(hwnd, &bounds, FALSE);
    }

    void layout() {
        for (HFONT font : {label, title, digits, compactDigits, outcomeFont, smallFont}) DeleteObject(font);
        label = CreateFontW(-px(14), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                            0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        title = CreateFontW(-px(25), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                            0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
        digits = CreateFontW(-px(41), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                             0, 0, CLEARTYPE_QUALITY, 0, L"Bahnschrift");
        compactDigits = CreateFontW(-px(27), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                                    0, 0, CLEARTYPE_QUALITY, 0, L"Bahnschrift");
        outcomeFont = CreateFontW(-px(34), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                                  0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        smallFont = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                            0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(label), TRUE);
        SendMessageW(damageReduction, WM_SETFONT, reinterpret_cast<WPARAM>(label), TRUE);
        SendMessageW(damageReduction, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), px(26));
        SendMessageW(damageReduction, CB_SETITEMHEIGHT, 0, px(25));
        MoveWindow(language, px(540), px(10), px(88), px(32), TRUE);
        MoveWindow(autoOracle, px(486), px(69), px(126), px(34), TRUE);
        MoveWindow(predict, px(32), px(170), px(112), px(35), TRUE);
        MoveWindow(edit, px(39), px(329), px(111), px(20), TRUE);
        MoveWindow(apply, px(165), px(321), px(92), px(35), TRUE);
        MoveWindow(refresh, px(265), px(321), px(65), px(35), TRUE);
        MoveWindow(refill, px(555), px(250), px(57), px(34), TRUE);
        MoveWindow(damageReduction, px(370), px(322), px(242), px(150), TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void text(HDC dc, std::wstring_view value, int x, int y, int right, int bottom,
              HFONT font, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
        RECT bounds{px(x), px(y), px(right), px(bottom)};
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color);
        const auto previous = SelectObject(dc, font);
        DrawTextW(dc, value.data(), static_cast<int>(value.size()), &bounds, flags | DT_NOPREFIX);
        SelectObject(dc, previous);
    }

    void render(HDC dc) {
        {
            Graphics graphics(dc);
            graphics.SetSmoothingMode(SmoothingModeAntiAlias);
            graphics.Clear(Color(255, 25, 21, 18));
            const REAL scale = static_cast<REAL>(dpi) / 96.0f;
            graphics.ScaleTransform(scale, scale);

            LinearGradientBrush hero(PointF(16, 180), PointF(628, 60),
                                     Color(255, 36, 29, 24), Color(255, 85, 49, 31));
            hero.SetWrapMode(WrapModeTileFlipXY);
            Pen copperRim(Color(255, 126, 87, 57), 1);
            rounded(graphics, hero, RectF(16, 54, 612, 168), 12, &copperRim);
            SolidBrush panel(Color(255, 36, 29, 24));
            Pen panelRim(Color(255, 81, 64, 50), 1);
            rounded(graphics, panel, RectF(16, 234, 326, 134), 12, &panelRim);
            rounded(graphics, panel, RectF(354, 234, 274, 134), 12, &panelRim);

            SolidBrush field(Color(255, 29, 23, 19));
            Pen fieldRim(GetFocus() == edit ? Color(255, 255, 194, 127) : Color(255, 81, 64, 50), 1);
            rounded(graphics, field, RectF(32, 321, 125, 35), 7, &fieldRim);
        }
        text(dc, L"ForgeTax", 17, 9, 420, 43, title, gold);
        text(dc, tr(L"锻造助手"), 380, 10, 530, 43, smallFont, muted,
             DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        text(dc, tr(L"下一锤预言"), 32, 67, 470, 91, label, muted);
        const bool predicted = oracle.outcome >= 0;
        text(dc, tr(predicted ? outcomes[oracle.outcome] : automatic.load() ? L"等待预言" : L"尚无预言"),
             32, 95, 470, 141, outcomeFont,
             predicted ? outcomeColors[static_cast<std::size_t>(oracle.outcome)] : muted);
        const bool chinese = uiLanguage.load() == Language::chinese;
        const auto detail = predicted
            ? (chinese ? std::to_wstring(oracle.sword) + L" 号剑 · 第 " + std::to_wstring(oracle.strike) + L" 锤"
                       : L"Sword #" + std::to_wstring(oracle.sword) + L" · strike #" + std::to_wstring(oracle.strike))
            : tr(L"砧上有可锻造的剑时可预言");
        text(dc, detail, 33, 140, 470, 162, smallFont, muted);
        text(dc, tr(L"当前金币"), 32, 246, 328, 268, label, muted);
        text(dc, balance, 32, 269, 328, 316, balance.size() <= 12 ? digits : compactDigits, ivory);
        const auto charges = oracle.charges >= 0 ? std::to_wstring(oracle.charges) + L" / 7" : L"—";
        text(dc, tr(L"水晶球充能  ") + charges, 370, 250, 550, 284, label, ivory,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        text(dc, tr(L"降低毁坏与损伤"), 370, 294, 612, 318, label, ivory,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        text(dc, pollError.empty() ? tr(status) + statusSuffix : tr(pollError), 17, 375, 628, 400, smallFont,
             pollError.empty() ? statusColor : coral,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    void paint() {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        RECT bounds{};
        GetClientRect(hwnd, &bounds);
        HDC buffer = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, bounds.right, bounds.bottom);
        if (buffer && bitmap) {
            const auto previous = SelectObject(buffer, bitmap);
            render(buffer);
            const auto& area = paint.rcPaint;
            BitBlt(dc, area.left, area.top, area.right - area.left, area.bottom - area.top,
                   buffer, area.left, area.top, SRCCOPY);
            SelectObject(buffer, previous);
        } else {
            render(dc);
        }
        if (bitmap) DeleteObject(bitmap);
        if (buffer) DeleteDC(buffer);
        EndPaint(hwnd, &paint);
    }

    std::wstring caption(int id) const {
        switch (id) {
        case writeId: return tr(L"加金币");
        case chargesId: return tr(L"补满");
        case predictionId: return tr(L"预言下一锤");
        case autoOracleId:
            return tr(automatic.load() ? L"●  自动预言 开" : L"○  自动预言 关");
        case languageId: return L"EN | 中文";
        default: return tr(L"刷新");
        }
    }

    void button(const DRAWITEMSTRUCT& item) {
        const bool langButton = item.CtlID == languageId;
        const bool hovered = hoveredButton == item.hwndItem;
        const bool primary = item.CtlID == writeId || item.CtlID == predictionId;
        const bool toggle = item.CtlID == autoOracleId;
        const bool switchedOn = toggle && automatic.load();
        const bool enabled = (item.itemState & ODS_DISABLED) == 0;
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        const bool focused = enabled && (item.itemState & ODS_FOCUS) != 0;
        const RECT bounds = item.rcItem;
        const int w = MulDiv(bounds.right - bounds.left, 96, static_cast<int>(dpi));
        const int h = MulDiv(bounds.bottom - bounds.top, 96, static_cast<int>(dpi));

        {
            Graphics graphics(item.hDC);
            graphics.Clear(langButton ? Color(255, 25, 21, 18) : Color(255, 36, 29, 24));
            graphics.SetSmoothingMode(SmoothingModeAntiAlias);
            const REAL scale = static_cast<REAL>(dpi) / 96.0f;
            graphics.ScaleTransform(scale, scale);
            if (toggle || item.CtlID == predictionId) {
                RECT position{};
                GetWindowRect(item.hwndItem, &position);
                MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&position), 2);
                const REAL x = position.left / scale;
                const REAL y = position.top / scale;
                LinearGradientBrush hero(PointF(16 - x, 180 - y), PointF(628 - x, 60 - y),
                                         Color(255, 36, 29, 24), Color(255, 85, 49, 31));
                hero.SetWrapMode(WrapModeTileFlipXY);
                graphics.FillRectangle(&hero, 0, 0, w + 1, h + 1);
            }

            Color top(255, 39, 30, 24);
            Color bottom(255, 29, 23, 19);
            if (primary && enabled) {
                top = pressed ? Color(255, 207, 151, 82)
                    : hovered ? Color(255, 255, 223, 169) : Color(255, 251, 206, 139);
                bottom = Color(255, 227, 169, 98);
            } else if (switchedOn) {
                top = Color(255, 37, 69, 56);
                bottom = Color(255, 27, 53, 43);
            } else if (pressed) {
                top = Color(255, 79, 54, 34);
            } else if (hovered && enabled) {
                top = Color(255, 66, 49, 35);
            }
            LinearGradientBrush fill(PointF(0, 0), PointF(0, static_cast<REAL>(h)), top, bottom);
            const Color edge = focused ? Color(255, 255, 220, 165)
                : switchedOn ? Color(255, 135, 177, 131) : Color(255, 101, 74, 52);
            Pen border(edge, focused ? 2.0f : 1.0f);
            rounded(graphics, fill, RectF(1, 1, static_cast<REAL>(w - 2), static_cast<REAL>(h - 2)), 7, &border);
        }
        if (langButton) {
            const bool chinese = uiLanguage.load() == Language::chinese;
            text(item.hDC, L"EN", 0, 0, w / 2 - 4, h, label, chinese ? muted : gold,
                 DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
            text(item.hDC, L"|", w / 2 - 4, 0, w / 2 + 4, h, smallFont, muted,
                 DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            text(item.hDC, L"中文", w / 2 + 4, 0, w, h, label, chinese ? gold : muted,
                 DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        } else {
            text(item.hDC, caption(static_cast<int>(item.CtlID)), 4, 0, w - 4, h, label,
                 enabled ? (primary ? RGB(37, 26, 18) : switchedOn ? mint : ivory) : muted,
                 DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        if (focused) {
            RECT focus{bounds.left + px(6), bounds.top + px(6),
                       bounds.right - px(6), bounds.bottom - px(6)};
            DrawFocusRect(item.hDC, &focus);
        }
    }

    void drawReduction(const DRAWITEMSTRUCT& item) {
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const auto brush = CreateSolidBrush(selected ? RGB(82, 55, 32) : inputColor);
        FillRect(item.hDC, &item.rcItem, brush);
        DeleteObject(brush);
        if (item.itemID < damageLevels.size()) {
            const auto level = damageLevels[item.itemID];
            const auto caption = level == 0 ? tr(L"关闭") : tr(L"降低 ") + std::to_wstring(level) + L"%";
            RECT bounds = item.rcItem;
            bounds.left += px(6);
            SetBkMode(item.hDC, TRANSPARENT);
            SetTextColor(item.hDC, ivory);
            const auto previous = SelectObject(item.hDC, smallFont);
            DrawTextW(item.hDC, caption.c_str(), -1, &bounds, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
            SelectObject(item.hDC, previous);
        }
        if (item.itemState & ODS_FOCUS) DrawFocusRect(item.hDC, &item.rcItem);
    }

    void showStatus(std::wstring value, COLORREF color, std::wstring suffix = L"") {
        if (value == status && color == statusColor && suffix == statusSuffix) return;
        status = std::move(value);
        statusSuffix = std::move(suffix);
        statusColor = color;
        redraw(16, 374, 629, 401);
    }

    void showPollError(const std::wstring& value) {
        if (value == pollError) return;
        pollError = value;
        redraw(16, 374, 629, 401);
    }

    void showData(std::wstring currentBalance, const OracleState& currentOracle) {
        if (balance != currentBalance) redraw(31, 268, 329, 318);
        if (oracle.charges != currentOracle.charges) redraw(369, 249, 551, 285);
        if (oracle.sword != currentOracle.sword || oracle.strike != currentOracle.strike
            || oracle.outcome != currentOracle.outcome) redraw(31, 94, 471, 163);
        balance = std::move(currentBalance);
        oracle = currentOracle;
    }

    int selectedReduction() const {
        const auto index = SendMessageW(damageReduction, CB_GETCURSEL, 0, 0);
        return index >= 0 && index < static_cast<LRESULT>(damageLevels.size())
            ? damageLevels[static_cast<std::size_t>(index)] : 0;
    }

    void start(bool write, bool refillCharges = false, bool predictStrike = false) {
        if (autoPolling) {
            queuedAction = write ? writeId : refillCharges ? chargesId : predictStrike ? predictionId : readId;
            return;
        }
        if (busy) return;
        std::int64_t value = 0;
        if (write) {
            wchar_t input[32]{};
            GetWindowTextW(edit, input, static_cast<int>(std::size(input)));
            try {
                value = amount(input);
            } catch (const wchar_t* message) {
                showStatus(message, coral);
                SetFocus(edit);
                return;
            }
        }

        busy = true;
        writing = write;
        showPollError(L"");
        EnableWindow(refresh, FALSE);
        EnableWindow(apply, FALSE);
        EnableWindow(refill, FALSE);
        EnableWindow(predict, FALSE);
        SendMessageW(edit, EM_SETREADONLY, TRUE, 0);
        showStatus(predictStrike ? L"正在预言下一锤…"
                   : write || refillCharges ? L"正在写入并核对…" : L"正在读取游戏数据…", gold);
        const int reduction = selectedReduction();
        try {
            worker = std::thread([this, write, value, refillCharges, predictStrike, reduction] {
                error.clear();
                try {
                    std::wostringstream diagnostics;
                    const std::int32_t full = 7;
                    result = operate(write ? &value : nullptr, diagnostics, true,
                                     refillCharges ? &full : nullptr, predictStrike, reduction);
                } catch (const wchar_t* message) {
                    error = message;
                } catch (const std::exception&) {
                    error = L"读取游戏进程时发生系统错误。";
                }
                PostMessageW(hwnd, completed, refillCharges, predictStrike);
            });
        } catch (const std::system_error&) {
            error = L"无法启动操作，请重试。";
            finish();
        }
    }

    void poll() {
        if (busy || autoPolling || GetTickCount64() < nextAutoPoll) return;
        const int reduction = selectedReduction();
        if (!automatic.load() && reduction != 100 && !watch.protectionRenewal) return;
        autoPolling = true;
        try {
            worker = std::thread([this, reduction] {
                error.clear();
                try {
                    result = pollOracle(watch, automatic, reduction);
                } catch (const wchar_t* message) {
                    error = message;
                } catch (const std::exception&) {
                    error = L"自动预言读取游戏失败。";
                }
                PostMessageW(hwnd, autoCompleted, 0, 0);
            });
        } catch (const std::system_error&) {
            autoPolling = false;
            showStatus(L"无法启动自动预言，请重试。", coral);
            nextAutoPoll = GetTickCount64() + 1200;
        }
    }

    void setLanguage(Language value) {
        uiLanguage.store(value);
        SetWindowTextW(hwnd, (L"ForgeTax · " + tr(L"锻造助手")).c_str());
        SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"输入增加金额").c_str()));
        for (const HWND control : {refresh, apply, refill, predict, autoOracle, language}) {
            SetWindowTextW(control, caption(GetDlgCtrlID(control)).c_str());
            InvalidateRect(control, nullptr, FALSE);
        }
        InvalidateRect(damageReduction, nullptr, FALSE);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void toggleAutomatic() {
        if (automatic.load()) {
            automatic.store(false);
            if (selectedReduction() != 100) showPollError(L"");
            showStatus(L"自动预言已关闭", muted);
        } else {
            automatic.store(true);
            nextAutoPoll = 0;
            showStatus(L"自动预言已开启", mint);
            poll();
        }
        SetWindowTextW(autoOracle, caption(autoOracleId).c_str());
        InvalidateRect(autoOracle, nullptr, FALSE);
        redraw(31, 94, 471, 163);
    }

    void finishPoll() {
        worker.join();
        autoPolling = false;
        const bool autoOn = automatic.load();
        const bool fullProtection = selectedReduction() == 100;
        if (autoOn || fullProtection) {
            nextAutoPoll = GetTickCount64() + (error.empty() ? 0 : 1000);
            showPollError(error);
            if (error.empty()) {
                showData(grouped(result.after), result.oracle);
                if (fullProtection && watch.protectionRenewal && status == L"正在启用落锤保护…")
                    showStatus(L"100% 落锤保护已开启", mint);
            } else {
                showData(L"—", {});
            }
        }
        if (queuedAction) {
            const int action = queuedAction;
            queuedAction = 0;
            start(action == writeId, action == chargesId, action == predictionId);
        }
    }

    void finish(bool refillCharges = false, bool predictStrike = false) {
        if (worker.joinable()) worker.join();
        busy = false;
        EnableWindow(refresh, TRUE);
        EnableWindow(apply, TRUE);
        EnableWindow(refill, TRUE);
        EnableWindow(predict, TRUE);
        SendMessageW(edit, EM_SETREADONLY, FALSE, 0);
        if (!error.empty()) {
            showData(L"—", {});
            showStatus(error, coral);
            return;
        }
        showData(grouped(result.after), result.oracle);
        showStatus(predictStrike ? L"预言已生成，落锤时按当前权重和签数校验"
                   : refillCharges ? L"充能已回读  7 / 7"
                   : writing ? L"写入成功   "
                             : L"游戏已连接  ·  数据已读取", mint,
                   writing && !predictStrike && !refillCharges
                       ? grouped(result.before) + L" → " + balance : L"");
    }
};

LRESULT CALLBACK handleWindow(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        window = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        window->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (!window) return DefWindowProcW(hwnd, message, wparam, lparam);
    switch (message) {
    case WM_CREATE: {
        const auto instance = reinterpret_cast<CREATESTRUCTW*>(lparam)->hInstance;
        window->dpi = GetDpiForWindow(hwnd);
        window->edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP
            | ES_AUTOHSCROLL | ES_NUMBER, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(inputId)), instance, nullptr);
        window->refresh = CreateWindowExW(0, L"BUTTON", L"刷新余额", WS_CHILD | WS_VISIBLE
            | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(readId)), instance, nullptr);
        window->apply = CreateWindowExW(0, L"BUTTON", L"加金币", WS_CHILD | WS_VISIBLE
            | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(writeId)), instance, nullptr);
        window->refill = CreateWindowExW(0, L"BUTTON", L"补满充能", WS_CHILD | WS_VISIBLE
            | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(chargesId)), instance, nullptr);
        window->predict = CreateWindowExW(0, L"BUTTON", L"预言下一锤", WS_CHILD | WS_VISIBLE
            | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(predictionId)), instance, nullptr);
        window->autoOracle = CreateWindowExW(0, L"BUTTON", L"自动预言 关", WS_CHILD | WS_VISIBLE
            | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(autoOracleId)), instance, nullptr);
        window->language = CreateWindowExW(0, L"BUTTON", L"EN | 中文", WS_CHILD | WS_VISIBLE
            | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(languageId)), instance, nullptr);
        window->damageReduction = CreateWindowExW(0, L"COMBOBOX", L"降低毁坏与损伤",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
            0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(damageReductionId)), instance, nullptr);
        if (!window->edit || !window->refresh || !window->apply || !window->refill
            || !window->predict || !window->autoOracle || !window->damageReduction
            || !window->language) return -1;
        for (HWND control : {window->refresh, window->refill, window->damageReduction,
                             window->apply, window->edit, window->autoOracle, window->predict,
                             window->language})
            SetWindowPos(control, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        for (const int level : damageLevels) {
            const auto caption = level == 0 ? tr(L"关闭") : tr(L"降低 ") + std::to_wstring(level) + L"%";
            SendMessageW(window->damageReduction, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(caption.c_str()));
        }
        SendMessageW(window->damageReduction, CB_SETCURSEL, 0, 0);
        SetTimer(hwnd, oracleTimer, 220, nullptr);
        SendMessageW(window->edit, EM_SETLIMITTEXT, 31, 0);
        SendMessageW(window->edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"输入增加金额").c_str()));
        for (HWND control : {window->refresh, window->apply, window->refill, window->predict,
                             window->autoOracle, window->language}) {
            const auto original = SetWindowLongPtrW(control, GWLP_WNDPROC,
                                                    reinterpret_cast<LONG_PTR>(handleButton));
            if (!buttonProc) buttonProc = reinterpret_cast<WNDPROC>(original);
            SetWindowTextW(control, window->caption(GetDlgCtrlID(control)).c_str());
        }
        window->layout();
        return 0;
    }
    case WM_DPICHANGED: {
        const auto bounds = reinterpret_cast<const RECT*>(lparam);
        window->dpi = HIWORD(wparam);
        SetWindowPos(hwnd, nullptr, bounds->left, bounds->top, bounds->right - bounds->left,
                     bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        window->layout();
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lparam) == window->edit) {
            auto dc = reinterpret_cast<HDC>(wparam);
            SetTextColor(dc, ivory);
            SetBkColor(dc, inputColor);
            return reinterpret_cast<LRESULT>(window->editBrush);
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wparam) == damageReductionId && HIWORD(wparam) == CBN_SELCHANGE) {
            window->nextAutoPoll = 0;
            window->showPollError(L"");
            window->showStatus(window->selectedReduction() == 100 ? L"正在启用落锤保护…" : L"损坏概率设置已更新", gold);
            window->poll();
        } else if (LOWORD(wparam) == inputId) {
            if (HIWORD(wparam) == EN_SETFOCUS || HIWORD(wparam) == EN_KILLFOCUS)
                window->redraw(31, 320, 160, 357);
        } else if (HIWORD(wparam) == BN_CLICKED) {
            if (LOWORD(wparam) == readId) window->start(false);
            if (LOWORD(wparam) == writeId) window->start(true);
            if (LOWORD(wparam) == chargesId) window->start(false, true);
            if (LOWORD(wparam) == predictionId) window->start(false, false, true);
            if (LOWORD(wparam) == autoOracleId) window->toggleAutomatic();
            if (LOWORD(wparam) == languageId)
                window->setLanguage(uiLanguage.load() == Language::chinese ? Language::english
                                                                           : Language::chinese);
        }
        return 0;
    case WM_TIMER:
        if (wparam == oracleTimer) window->poll();
        return 0;
    case autoCompleted:
        window->finishPoll();
        return 0;
    case completed:
        window->finish(wparam != 0, lparam != 0);
        return 0;
    case WM_DRAWITEM:
        if (wparam == damageReductionId) {
            window->drawReduction(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        }
        if (wparam == readId || wparam == writeId || wparam == chargesId
            || wparam == predictionId || wparam == autoOracleId || wparam == languageId) {
            window->button(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        }
        break;
    case WM_PAINT:
        window->paint();
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_DESTROY:
        window->automatic.store(false);
        KillTimer(hwnd, oracleTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

int showWindow(HINSTANCE instance, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &input, nullptr) != Ok) return 1;
    Window window;
    constexpr wchar_t className[] = L"ForgeTaxTrainer";
    WNDCLASSW wc{};
    wc.lpfnWndProc = handleWindow;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);

    const UINT dpi = GetDpiForSystem();
    RECT bounds{0, 0, MulDiv(width, static_cast<int>(dpi), 96),
                MulDiv(height, static_cast<int>(dpi), 96)};
    AdjustWindowRectExForDpi(&bounds, style, FALSE, 0, dpi);
    HWND hwnd = CreateWindowExW(0, className, L"ForgeTax · Forge Helper", style,
                              CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
                              bounds.bottom - bounds.top, nullptr, nullptr, instance, &window);
    if (!hwnd) {
        GdiplusShutdown(token);
        return 1;
    }

    constexpr DWORD darkTitleBar = 20;
    constexpr DWORD captionColor = 35;
    constexpr DWORD captionText = 36;
    const BOOL dark = TRUE;
    const COLORREF caption = background;
    DwmSetWindowAttribute(hwnd, darkTitleBar, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, captionColor, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, captionText, &ivory, sizeof(ivory));
    ShowWindow(hwnd, show);
    SetFocus(window.edit);
    window.start(false);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd == window.edit) {
            window.start(true);
            continue;
        }
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    GdiplusShutdown(token);
    return static_cast<int>(msg.wParam);
}

void consoleText(DWORD stream, const std::wstring& text) {
    HANDLE destination = GetStdHandle(stream);
    if (!destination || destination == INVALID_HANDLE_VALUE) return;
    const auto length = static_cast<int>(text.size());
    DWORD mode = 0, written = 0;
    if (GetConsoleMode(destination, &mode)) {
        std::wstring lines;
        for (wchar_t ch : text) {
            if (ch == L'\n') lines += L'\r';
            lines += ch;
        }
        WriteConsoleW(destination, lines.data(), static_cast<DWORD>(lines.size()), &written, nullptr);
        return;
    }
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), length, utf8.data(), bytes, nullptr, nullptr);
    WriteFile(destination, utf8.data(), static_cast<DWORD>(bytes), &written, nullptr);
}

int commandLine(int argc, wchar_t** argv) {
    AttachConsole(ATTACH_PARENT_PROCESS);
    std::wostringstream log;
    if (argc >= 3 && std::wstring_view(argv[1]) == L"--lang") {
        uiLanguage.store(std::wstring_view(argv[2]) == L"zh" ? Language::chinese : Language::english);
        argv[2] = argv[0];
        argv += 2;
        argc -= 2;
    }
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"--read") {
            operate(nullptr, log);
        } else if (argc == 3 && std::wstring_view(argv[1]) == L"--set") {
            const auto value = amount(argv[2]);
            operate(&value, log);
        } else if (argc == 3 && std::wstring_view(argv[1]) == L"--add") {
            const auto value = amount(argv[2]);
            operate(&value, log, true);
        } else if (argc == 3 && std::wstring_view(argv[1]) == L"--charges") {
            const auto value = amount(argv[2]);
            if (value < 1 || value > 7) throw L"充能必须在 1 至 7 之间。";
            const auto charges = static_cast<std::int32_t>(value);
            operate(nullptr, log, false, &charges);
        } else if ((argc == 2 || argc == 3) && std::wstring_view(argv[1]) == L"--predict") {
            const auto reduction = argc == 3 ? amount(argv[2]) : 0;
            if (reduction > 100) throw L"损坏降低比例必须是 0 至 100 的整数。";
            operate(nullptr, log, false, nullptr, true, static_cast<int>(reduction));
        } else {
            throw L"用法为 Trainer.exe --read、--predict、--add 增加金额、--set 目标金额或 --charges 数量。";
        }
        consoleText(STD_OUTPUT_HANDLE, log.str());
        return 0;
    } catch (const wchar_t* message) {
        consoleText(STD_OUTPUT_HANDLE, log.str());
        consoleText(STD_ERROR_HANDLE, tr(message) + L'\n');
        return 1;
    }
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    const int result = argc > 1 ? commandLine(argc, argv) : showWindow(instance, show);
    LocalFree(argv);
    return result;
}


