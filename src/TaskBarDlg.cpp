// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  TaskBarDlg.cpp —— 任务栏窗口实现：SetParent 嵌入、逐像素 alpha 绘制、定位防抖
//
//  Copyright (C) 2026  Wilson Xu
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <https://www.gnu.org/licenses/>.
// ============================================================================
#include "stdafx.h"
#include "TaskBarDlg.h"
#include "resource.h"

#define IDM_AUTOSTART 40020
#define IDM_EXIT 40010

/// 是否已设开机自启
static bool IsAutoStartEnabled()
{
    HKEY k = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    const LONG r = ::RegQueryValueExW(k, L"TrafficBar", nullptr, &type, nullptr, nullptr);
    ::RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static void SetAutoStart(bool enable)
{
    HKEY k = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;

    if (enable)
    {
        wchar_t path[MAX_PATH]{};
        ::GetModuleFileNameW(nullptr, path, MAX_PATH);
        CString quoted;
        quoted.Format(_T("\"%s\""), path);
        ::RegSetValueExW(k, L"TrafficBar", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(static_cast<LPCWSTR>(quoted)),
            static_cast<DWORD>((quoted.GetLength() + 1) * sizeof(wchar_t)));
    }
    else
    {
        ::RegDeleteValueW(k, L"TrafficBar");
    }
    ::RegCloseKey(k);
}

// ---------------------------------------------------------------------------
// CDib32
// ---------------------------------------------------------------------------
bool CDib32::Create(int w, int h)
{
    if (w <= 0 || h <= 0)
        return false;
    Destroy();

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;   // 负数 = 自上而下，正好对应屏幕顺序
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    m_dc = ::CreateCompatibleDC(nullptr);
    if (m_dc == nullptr)
        return false;

    void* bits = nullptr;
    m_bmp = ::CreateDIBSection(m_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (m_bmp == nullptr || bits == nullptr)
    {
        Destroy();
        return false;
    }
    m_old = static_cast<HBITMAP>(::SelectObject(m_dc, m_bmp));
    m_bits = bits;
    m_w = w;
    m_h = h;
    return true;
}

void CDib32::Destroy()
{
    if (m_dc != nullptr)
    {
        if (m_old != nullptr)
            ::SelectObject(m_dc, m_old);
        if (m_bmp != nullptr)
            ::DeleteObject(m_bmp);
        ::DeleteDC(m_dc);
    }
    m_dc = nullptr;
    m_bmp = nullptr;
    m_old = nullptr;
    m_bits = nullptr;
    m_w = 0;
    m_h = 0;
}

// ---------------------------------------------------------------------------
// 辅助
// ---------------------------------------------------------------------------
/// 输出本进程的完整性级别与提权类型，用来诊断 SetParent 被拒的原因
static void LogProcessRights()
{
    HANDLE tok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &tok))
    {
        LogLine(_T("OpenProcessToken 失败"));
        return;
    }

    DWORD cb = 0;
    ::GetTokenInformation(tok, TokenIntegrityLevel, nullptr, 0, &cb);
    if (cb > 0)
    {
        BYTE* buf = new (std::nothrow) BYTE[cb];
        if (buf && ::GetTokenInformation(tok, TokenIntegrityLevel, buf, cb, &cb))
        {
            TOKEN_MANDATORY_LABEL* tml = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf);
            DWORD* rid = static_cast<DWORD*>(::GetSidSubAuthority(tml->Label.Sid,
                static_cast<DWORD>(*::GetSidSubAuthorityCount(tml->Label.Sid) - 1)));
            CString s;
            s.Format(_T("完整性 RID=0x%X (0x2000=中 0x3000=高 0x4000=系统)"), *rid);
            LogLine(s);
        }
        delete[] buf;
    }

    DWORD elevType = 0;
    cb = sizeof(elevType);
    if (::GetTokenInformation(tok, TokenElevationType, &elevType, cb, &cb))
    {
        CString s;
        s.Format(_T("提权类型=%s"), elevType == TokenElevationTypeFull ? _T("Full")
            : elevType == TokenElevationTypeLimited ? _T("Limited(被UAC过滤)") : _T("Default"));
        LogLine(s);
    }
    ::CloseHandle(tok);
}
static bool IsTaskbarDark()
{
    DWORD v = 1, sz = sizeof(v), type = 0;
    HKEY k = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        ::RegQueryValueExW(k, L"SystemUsesLightTheme", nullptr, &type,
            reinterpret_cast<LPBYTE>(&v), &sz);
        ::RegCloseKey(k);
    }
    return v == 0; // SystemUsesLightTheme = 0 → 深色
}

static CString FormatSpeed(double bps)
{
    CString s;
    if (bps < 1.0)
        s = _T("0 B/s");
    else if (bps < 1024.0)
        s.Format(_T("%.0f B/s"), bps);
    else if (bps < 1024.0 * 1024.0)
        s.Format(_T("%.0f K/s"), bps / 1024.0);
    else if (bps < 1024.0 * 1024.0 * 1024.0)
        s.Format(_T("%.1f M/s"), bps / 1024.0 / 1024.0);
    else
        s.Format(_T("%.2f G/s"), bps / 1024.0 / 1024.0 / 1024.0);
    return s;
}

/// 网速简写：↑10K/s 这种连写形式，< 512 B/s 直接显示 0
static CString FormatSpeedShort(double bps)
{
    CString s;
    if (bps < 512.0)
        s = _T("0");
    else if (bps < 1048576.0)
        s.Format(_T("%.0fK/s"), bps / 1024.0);
    else if (bps < 1073741824.0)
        s.Format(_T("%.1fM/s"), bps / 1048576.0);
    else
        s.Format(_T("%.2fG/s"), bps / 1073741824.0);
    return s;
}

/// 温度取整，无效返回 "--"
static CString FormatTempNum(float temp)
{
    CString s;
    if (temp > 0.0f && temp < 200.0f)
        s.Format(_T("%.0f"), temp);
    else
        s = _T("--");
    return s;
}

/// 功耗取整，无效返回 "--"
static CString FormatPowerNum(double power)
{
    CString s;
    if (power > 0.5 && power < 2000.0)
        s.Format(_T("%.0f"), power);
    else
        s = _T("--");
    return s;
}

// ---------------------------------------------------------------------------
// CTaskBarDlg
// ---------------------------------------------------------------------------
BEGIN_MESSAGE_MAP(CTaskBarDlg, CDialogEx)
    ON_WM_PAINT()
    ON_WM_TIMER()
    ON_WM_DESTROY()
    ON_WM_RBUTTONUP()
    ON_MESSAGE(WM_TRAYICON, &CTaskBarDlg::OnTrayIcon)
END_MESSAGE_MAP()

CTaskBarDlg::CTaskBarDlg()
    : CDialogEx(IDD_TASKBAR_DLG)
{
}

CTaskBarDlg::~CTaskBarDlg()
{
    if (m_hQuitEvent)
        ::CloseHandle(m_hQuitEvent);
}

/// 创建无模式对话框窗口。
///
/// 这里绝对不能跟一句 SetWindowPos 去挪窗口。CDialogEx::Create 内部会
/// 触发 OnInitDialog，DockOnce 在那里已经算好位置贴到任务栏上了；
/// 如果 Create 返回后再挪一次，窗口会被甩到屏幕外，而 DockOnce 的
/// 「锚点没变就不重排」判断会让它再也回不来（排查了很久的一个坑）。
BOOL CTaskBarDlg::Create()
{
    // 注意：CDialogEx::Create 内部会触发 OnInitDialog，DockOnce 在那里已经把窗口
    // 定位到任务栏上；这里绝不能再 SetWindowPos 挪走，否则窗口会停在屏幕外，
    // 而 DockOnce 的缓存判断会让它再也回不来。
    return CDialogEx::Create(IDD_TASKBAR_DLG, nullptr);
}

/// 初始化：窗口样式、字体、退出信号、定时器、嵌入、托盘。
BOOL CTaskBarDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    // 关键：必须用分层窗口，否则 Win11 的 XAML 任务栏会把 SetParent 上来的
    // 普通 GDI 子窗口整个吞掉（SetParent 成功但屏幕上什么都没有）
    ModifyStyleEx(0, WS_EX_TOOLWINDOW | WS_EX_LAYERED);

    // 字体：标签用雅黑（灰），数值用 Consolas 粗体（彩色，数字等宽不跳）
    m_fontLabel.CreateFont(-10, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, _T("Microsoft YaHei UI"));
    m_fontValue.CreateFont(-14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, _T("Consolas"));
    m_fontNet.CreateFont(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, _T("Consolas"));

    m_dark = IsTaskbarDark();
    LogProcessRights();

    // 退出信号：允许任意进程（含非提升的脚本）通知本程序退出
    SECURITY_DESCRIPTOR sd;
    ::InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    ::SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{ sizeof(SECURITY_ATTRIBUTES), &sd, FALSE };
    m_hQuitEvent = ::CreateEventW(&sa, TRUE, FALSE, L"Local\\TrafficBar_Quit");

    m_net.Sample();
    m_bat.Sample();
    m_hw.Init();
    if (m_hw.Available())
        m_hw.Sample();

    SetTimer(TIMER_SAMPLE, 1000, nullptr);
    SetTimer(TIMER_DOCK, 1000, nullptr);

    DockOnce();
    InitTray();
    return TRUE;
}

void CTaskBarDlg::InitTray()
{
    m_nid.cbSize = sizeof(NOTIFYICONDATA);
    m_nid.hWnd = GetSafeHwnd();
    m_nid.uID = TRAYICON_ID;
    m_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    m_nid.uCallbackMessage = WM_TRAYICON;
    m_nid.hIcon = static_cast<HICON>(::LoadImage(AfxGetInstanceHandle(),
        MAKEINTRESOURCE(IDI_TRAFFICBAR), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    if (m_nid.hIcon == nullptr)
        m_nid.hIcon = ::LoadIcon(nullptr, IDI_APPLICATION);
    _tcscpy_s(m_nid.szTip, _T("TrafficBar 任务栏监控"));
    m_trayAdded = (::Shell_NotifyIcon(NIM_ADD, &m_nid) != FALSE);
}

void CTaskBarDlg::RemoveTray()
{
    if (m_trayAdded)
    {
        ::Shell_NotifyIcon(NIM_DELETE, &m_nid);
        m_trayAdded = false;
    }
}

/// 定时器：采样 + 定位。
/// 采样用 1 秒；定位也 1 秒一次，用来跟随任务栏图标增减、分辨率或方向变化。
void CTaskBarDlg::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == TIMER_SAMPLE)
    {
        m_net.Sample();
        m_bat.Sample();
        if (m_hw.Available())
            m_hw.Sample();
        m_dark = IsTaskbarDark();
        UpdateLayered();

        if (m_hQuitEvent && ::WaitForSingleObject(m_hQuitEvent, 0) == WAIT_OBJECT_0)
        {
            RemoveTray();
            ::PostQuitMessage(0);
            return;
        }
    }
    else if (nIDEvent == TIMER_DOCK)
    {
        DockOnce();
    }
    CDialogEx::OnTimer(nIDEvent);
}

void CTaskBarDlg::OnDestroy()
{
    KillTimer(TIMER_SAMPLE);
    KillTimer(TIMER_DOCK);
    RemoveTray();
    ::PostQuitMessage(0);
    CDialogEx::OnDestroy();
}

/// 把窗口挂到任务栏托盘区左侧。
///
/// 三个容易踩的点：
///   1. SetParent 跨进程需要足够的权限。管理员运行没问题；如果 exe 文件被
///      打了「低完整性」标签（OneDrive 同步会干这事），进程也跟着变 Low，
///      这里就会返回 err=5。用 icacls 把标签改回 Medium 即可。
///   2. 变化判据必须用「托盘区宽度」而不是左边距。窗口一旦嵌进任务栏，
///      托盘区的 left 会跟着我们的窗口一起移动，拿 left 当判据会形成
///      窗口左移→锚点左移→窗口再左移 的反馈震荡。
///   3. 只 SetParent，绝不把窗口样式改成 WS_CHILD —— Win11 的 XAML 任务栏
///      会把真正的子窗口吞掉（不可见），保持 WS_POPUP 才能正常显示。
void CTaskBarDlg::DockOnce()
{
    HWND hTray = ::FindWindow(_T("Shell_TrayWnd"), nullptr);
    if (hTray == nullptr)
    {
        m_hTaskbar = nullptr;
        return;
    }
    m_hTaskbar = hTray;

    HWND hNotify = ::FindWindowEx(hTray, nullptr, _T("TrayNotifyWnd"), nullptr);
    if (hNotify == nullptr)
        return;

    RECT trayRect{}, notifyRect{};
    if (!::GetWindowRect(hTray, &trayRect)) return;
    if (!::GetWindowRect(hNotify, &notifyRect)) return;

    // 锚点校验：Win11 的 TrayNotifyWnd 偶尔返回屏幕外垃圾值
    int screenW = ::GetSystemMetrics(SM_CXSCREEN);
    if (notifyRect.left < 0 || notifyRect.left > screenW ||
        notifyRect.right <= notifyRect.left)
        return;

    // 只换父窗口，绝不改样式（转 WS_CHILD 会被 XAML 任务栏吞掉）
    HWND hCurParent = ::GetAncestor(GetSafeHwnd(), GA_PARENT);
    if (hCurParent != hTray)
    {
        HWND hPrev = ::SetParent(GetSafeHwnd(), hTray);
        DWORD err = ::GetLastError();
        HWND hNow = ::GetAncestor(GetSafeHwnd(), GA_PARENT);
        // 只在状态变化时记录，失败后每秒重试不要刷屏
        static DWORD lastErr = 0xFFFFFFFF;
        if (err != lastErr)
        {
            lastErr = err;
            CString msg;
            msg.Format(L"SetParent prev=%p err=%lu nowParent=0x%X tray=0x%X admin=%d",
                (void*)hPrev, err, (unsigned)(UINT_PTR)hNow, (unsigned)(UINT_PTR)hTray,
                IsUserAnAdmin() ? 1 : 0);
            LogLine(msg);
        }
        m_lastNotifyW = INT_MIN;
    }

    int trayH = trayRect.bottom - trayRect.top;
    m_h = (trayH > 20) ? (trayH - 2) : 44;

    // 变化判据用「托盘区宽度」而不是左边距：本窗口一旦嵌入任务栏，
    // 托盘区的 left 会跟着我们的窗口一起动，拿 left 当判据会形成
    // 窗口左移→锚点左移→窗口再左移 的反馈震荡（宽度不受影响）
    const int notifyW = notifyRect.right - notifyRect.left;
    if (notifyW == m_lastNotifyW &&
        trayRect.top == m_lastTrayTop &&
        trayH == m_lastTrayHeight &&
        m_w == m_lastWidth)
        return;

    m_lastNotifyW = notifyW;
    m_lastTrayTop = trayRect.top;
    m_lastTrayHeight = trayH;
    m_lastWidth = m_w;

    int x = notifyRect.left - m_w + 2;
    int y = trayRect.top + (trayH - m_h) / 2;

    POINT pt{ x, y };
    ::MapWindowPoints(nullptr, hTray, &pt, 1);

    ::SetWindowPos(GetSafeHwnd(), nullptr, pt.x, pt.y, m_w, m_h,
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);

    {
        CRect wr{}, cr{};
        ::GetWindowRect(GetSafeHwnd(), &wr);
        GetClientRect(&cr);
        CString msg;
        msg.Format(L"DOCK win=(%d,%d,%d,%d) client=%dx%d want=%dx%d anchorX=%d trayH=%d",
            wr.left, wr.top, wr.right, wr.bottom,
            cr.Width(), cr.Height(), m_w, m_h, notifyRect.left, trayH);
        LogLine(msg);
    }
}

/// 绘制入口。内容实际由 UpdateLayered 推给 DWM，
/// 这里只负责响应重绘请求、保持 WM_PAINT 不被反复触发。
void CTaskBarDlg::OnPaint()
{
    // 分层窗口的内容由 UpdateLayeredWindow 直接推给 DWM，这里只为验证重绘请求
    CPaintDC dc(this);
    UpdateLayered();
}

/// 画一帧内容。
///
/// maskOnly = true 时所有元素都画成纯白：这张图只用来求每个像素的
/// 「覆盖率」，作为 alpha 通道使用，颜色信息会被丢掉。
/// maskOnly = false 时按真实配色画在黑底上，因为画在黑底上，
/// 抗锯齿产生的中间色正好等于「颜色 × 覆盖率」，天然就是预乘 alpha，
/// 可以直接和遮罩算出的 alpha 一起交给 UpdateLayeredWindow。
void CTaskBarDlg::DrawContent(CDC& dc, const CRect& rc, bool maskOnly)
{
    dc.SetBkMode(TRANSPARENT);

    const int H = rc.Height();
    const int rowH = H / 2;

    // 配色对齐 openrevo-hw-bar：深色/浅色各一套
    const COLORREF colDim = maskOnly ? RGB(255, 255, 255)
        : (m_dark ? RGB(0x9A, 0x9A, 0x9A) : RGB(0x6B, 0x6B, 0x6B));
    const COLORREF colFg = maskOnly ? RGB(255, 255, 255)
        : (m_dark ? RGB(0xF2, 0xF2, 0xF2) : RGB(0x1B, 0x1B, 0x1B));
    const COLORREF colWarm = maskOnly ? RGB(255, 255, 255)
        : (m_dark ? RGB(0xFF, 0xB7, 0x4D) : RGB(0xC2, 0x41, 0x0C));
    const COLORREF colHot = maskOnly ? RGB(255, 255, 255)
        : (m_dark ? RGB(0xFF, 0x6B, 0x6B) : RGB(0xB9, 0x1C, 0x1C));
    const COLORREF colUp = maskOnly ? RGB(255, 255, 255)
        : (m_dark ? RGB(0x6C, 0xCB, 0x5F) : RGB(0x15, 0x80, 0x3D));
    const COLORREF colDown = maskOnly ? RGB(255, 255, 255)
        : (m_dark ? RGB(0x6C, 0xB8, 0xFF) : RGB(0x1D, 0x4E, 0xD8));

    // 列：网速 / CPU / GPU / 整机·电池
    const int colX[4] = { 4, 58, 122, 186 };
    const int colW[4] = { 54, 64, 64, 74 };
    const int labelW = 26;

    CFont* oldFont = dc.GetCurrentFont();

    // 温度色阶：>=85 红，>=70 橙，其余用前景色
    auto heat = [&](float t, COLORREF normal) -> COLORREF
    {
        if (t >= 85.0f) return colHot;
        if (t >= 70.0f) return colWarm;
        return normal;
    };

    // 标签 + 数值 + 单位（单位用灰色小字跟在数值后，和 hw-bar 一致）
    auto cell = [&](int col, int row, const CString& label, const CString& value,
        const CString& unit, COLORREF color)
    {
        const int x = colX[col];
        const int y = row * rowH;

        CRect rcLabel(x, y, x + labelW - 4, y + rowH);
        dc.SelectObject(&m_fontLabel);
        dc.SetTextColor(colDim);
        dc.DrawText(label, &rcLabel, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        dc.SelectObject(&m_fontValue);
        dc.SetTextColor(color);
        CRect rcValue(x + labelW, y, x + colW[col], y + rowH);
        dc.DrawText(value, &rcValue, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        if (!unit.IsEmpty())
        {
            const CSize vs = dc.GetTextExtent(value);
            CRect rcUnit(x + labelW + vs.cx + 3, y, x + colW[col] + 24, y + rowH);
            dc.SelectObject(&m_fontLabel);
            dc.SetTextColor(colDim);
            dc.DrawText(unit, &rcUnit, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    };

    // 第一列：网速整体彩色连写
    auto netCell = [&](int row, LPCTSTR arrow, double bps, COLORREF color)
    {
        CString s(arrow);
        s += FormatSpeedShort(bps);
        CRect rc(colX[0], row * rowH, colX[0] + colW[0] + 20, (row + 1) * rowH);
        dc.SelectObject(&m_fontNet);
        dc.SetTextColor(color);
        dc.DrawText(s, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    };

    netCell(0, _T("↑"), m_net.TxSpeed(), colUp);
    netCell(1, _T("↓"), m_net.RxSpeed(), colDown);

    // CPU / GPU：上排温度，下排功耗
    const float cpuT = m_hw.CpuTemp();
    const float gpuT = m_hw.GpuTemp();
    cell(1, 0, _T("CPU"), FormatPowerNum(m_hw.CpuPower()), _T("W"), colFg);
    cell(1, 1, _T("CPU"), FormatTempNum(cpuT), _T("°C"), heat(cpuT, colFg));
    cell(2, 0, _T("GPU"), FormatPowerNum(m_hw.GpuPower()), _T("W"), colFg);
    cell(2, 1, _T("GPU"), FormatTempNum(gpuT), _T("°C"), heat(gpuT, colFg));

    // 整机功耗：放电时用电芯实测放电功率，插电时回退到 CPU+GPU 相加
    const bool onBattery = !m_bat.PowerOnline();
    const double dischargeW = m_bat.SystemPowerW();
    double totalW = -1.0;
    if (onBattery && dischargeW > 0)
    {
        totalW = dischargeW;
    }
    else
    {
        const double cpuW = m_hw.CpuPower();
        const double gpuW = m_hw.GpuPower();
        if (cpuW > 0 || gpuW > 0)
            totalW = (cpuW > 0 ? cpuW : 0) + (gpuW > 0 ? gpuW : 0);
    }
    cell(3, 0, _T("整机"), FormatPowerNum(totalW), _T("W"), colFg);

    // 电池：接着电显示 AC，否则显示电量
    // 电池：充电/接着电显示 AC，脱电显示剩余续航（和 hw-bar 一致）
    const bool charging = m_bat.PowerOnline() || m_bat.Charging();
    CString batText;
    COLORREF batColor = colFg;
    if (charging)
    {
        batText = _T("AC");
    }
    else
    {
        const int m = m_bat.RuntimeMinutes();
        if (m <= 0 || m > 1440)
        {
            batText = _T("--");
        }
        else
        {
            const int h = m / 60;
            const int mm = m % 60;
            if (h > 0)
                batText.Format(_T("%dh%02d"), h, mm);
            else
                batText.Format(_T("%dm"), m);
        }
        batColor = colWarm;
    }
    cell(3, 1, _T("电池"), batText, _T(""), batColor);

    if (oldFont)
        dc.SelectObject(oldFont);
}
/// 用逐像素 alpha 把内容推给窗口。
///
/// 为什么不用色键抠像（SetLayeredWindowAttributes + LWA_COLORKEY）：
/// 色键模式下文字的抗锯齿像素会和背景色混合，抠像抠不干净，
/// 每个字周围都会糊一圈洋红/粉色描边，放大看很明显。
///
/// 这里的做法是画两遍：
///   · 遮罩层 —— 黑底白字，亮度就是覆盖率，拿来当 alpha；
///   · 颜色层 —— 黑底彩色字，因为混在黑上，RGB 已经是「颜色 × alpha」；
/// 两者合成出 32 位 ARGB，用 ULW_ALPHA 交给 DWM，边缘就干净了。
void CTaskBarDlg::UpdateLayered()
{
    CRect rc;
    GetClientRect(&rc);
    const int w = rc.Width();
    const int h = rc.Height();
    if (w <= 0 || h <= 0)
        return;

    if (!m_dibColor.Matches(w, h))
    {
        if (!m_dibColor.Create(w, h))
            return;
        if (!m_dibMask.Create(w, h))
            return;
    }

    // 颜色层：黑底彩色文字（在纯黑上混合，正好得到预乘 alpha 的 RGB）
    {
        CDC cdc;
        cdc.Attach(m_dibColor.Dc());
        cdc.FillSolidRect(&rc, RGB(0, 0, 0));
        DrawContent(cdc, rc, false);
        cdc.Detach();
    }

    // 遮罩层：黑底白色文字（亮度就是覆盖率）
    {
        CDC mdc;
        mdc.Attach(m_dibMask.Dc());
        mdc.FillSolidRect(&rc, RGB(0, 0, 0));
        DrawContent(mdc, rc, true);
        mdc.Detach();
    }

    // 用遮罩亮度当 alpha，逐像素写进颜色层（BGRA 布局，第 4 字节是 A）
    BYTE* colorBits = static_cast<BYTE*>(m_dibColor.Bits());
    const BYTE* maskBits = static_cast<const BYTE*>(m_dibMask.Bits());
    const int total = w * h;
    for (int i = 0; i < total; ++i)
    {
        const BYTE* mp = maskBits + i * 4;
        BYTE a = mp[0];
        if (mp[1] > a) a = mp[1];
        if (mp[2] > a) a = mp[2];
        colorBits[i * 4 + 3] = a;
    }

    HDC screenDc = ::GetDC(nullptr);
    if (screenDc != nullptr)
    {
        SIZE size{ w, h };
        POINT src{ 0, 0 };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        ::UpdateLayeredWindow(GetSafeHwnd(), screenDc, nullptr, &size,
            m_dibColor.Dc(), &src, 0, &bf, ULW_ALPHA);
        ::ReleaseDC(nullptr, screenDc);
    }
}

void CTaskBarDlg::OnRButtonUp(UINT nFlags, CPoint point)
{
    CPoint pt;
    ::GetCursorPos(&pt);
    ShowTrayMenu(pt);
    CDialogEx::OnRButtonUp(nFlags, point);
}

/// 托盘图标回调：右键弹出菜单。
LRESULT CTaskBarDlg::OnTrayIcon(WPARAM wParam, LPARAM lParam)
{
    if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU)
    {
        CPoint pt;
        ::GetCursorPos(&pt);
        ShowTrayMenu(pt);
    }
    return 0;
}

/// 右键菜单：开机自启动开关、退出。
/// 菜单弹出前要 SetForegroundWindow，否则点菜单外面时菜单不消失。
void CTaskBarDlg::ShowTrayMenu(CPoint pt)
{
    CMenu menu;
    menu.CreatePopupMenu();
    menu.AppendMenu(MF_STRING, IDM_AUTOSTART, _T("开机自启动"));
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, IDM_EXIT, _T("退出"));

    menu.CheckMenuItem(IDM_AUTOSTART, IsAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED);

    ::SetForegroundWindow(GetSafeHwnd());
    UINT cmd = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, this);

    switch (cmd)
    {
    case IDM_AUTOSTART:
        SetAutoStart(!IsAutoStartEnabled());
        break;
    case IDM_EXIT:
        RemoveTray();
        ::PostQuitMessage(0);
        return;
    default:
        return;
    }
    UpdateLayered();
}
