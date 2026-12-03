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

// 菜单命令
#define IDM_SHOW_NET     40101
#define IDM_SHOW_CPU     40102
#define IDM_SHOW_GPU     40103
#define IDM_SHOW_SYS     40104
#define IDM_SHOW_BAT     40105
#define IDM_INTERVAL_1S  40201
#define IDM_INTERVAL_2S  40202
#define IDM_INTERVAL_5S  40203
#define IDM_FONT_SIZE    40301
#define IDM_GAP_SET      40401
#define IDM_AUTOSTART    40020
#define IDM_ABOUT        40030
#define IDM_EXIT         40010

// 硬件采样连续崩溃这么多次后就停掉，避免每秒炸一次拖垮进程
static const int kMaxHwFailures = 3;

/// 配置文件路径（exe 同目录 config.ini）
static CString& ConfigPath()
{
    static CString path;
    if (path.IsEmpty())
    {
        wchar_t exe[MAX_PATH]{};
        ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
        path = exe;
        const int slash = path.ReverseFind(L'\\');
        if (slash > 0)
            path = path.Left(slash + 1);
        path += L"config.ini";
    }
    return path;
}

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

/// 任务栏当前是否深色（跟随系统「Windows 模式」）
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

// 字号与间距都允许用户手填，这里只定义合法范围
static const int kFontSizeMin = 8;
static const int kFontSizeMax = 24;
static const int kRowGapMin = -12;
static const int kRowGapMax = 20;

static int ClampInt(int v, int lo, int hi)
{
    return (v < lo) ? lo : (v > hi ? hi : v);
}

// ---------------------------------------------------------------------------
// CInputDlg —— 数值输入对话框
// ---------------------------------------------------------------------------
/// 让用户手填一个整数值（字体大小、行间距都用它）。
/// 复用资源里的 IDD_INPUT_DLG，不必为每种用途单独建模板。
class CInputDlg : public CDialogEx
{
public:
    CInputDlg(CWnd* parent, LPCTSTR caption, LPCTSTR prompt, int value)
        : CDialogEx(IDD_INPUT_DLG, parent)
        , m_caption(caption)
        , m_prompt(prompt)
        , m_value(value)
    {
    }

    int m_value;

protected:
    BOOL OnInitDialog() override
    {
        CDialogEx::OnInitDialog();
        SetWindowText(m_caption);
        SetDlgItemText(IDC_INPUT_LABEL, m_prompt);

        CString v;
        v.Format(_T("%d"), m_value);
        SetDlgItemText(IDC_INPUT_EDIT, v);

        // 打开就把原值选中，用户直接输入即可覆盖
        if (CEdit* edit = static_cast<CEdit*>(GetDlgItem(IDC_INPUT_EDIT)))
        {
            edit->SetSel(0, -1);
            edit->SetFocus();
        }
        return FALSE;   // 焦点已经手动设过，不再让框架重设
    }

    void OnOK() override
    {
        CString s;
        GetDlgItemText(IDC_INPUT_EDIT, s);
        s.Trim();
        if (!s.IsEmpty())
            m_value = _ttoi(s);
        CDialogEx::OnOK();
    }

private:
    CString m_caption;
    CString m_prompt;
};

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
    StopSampler();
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
    return CDialogEx::Create(IDD_TASKBAR_DLG, nullptr);
}

/// 初始化：配置、窗口样式、字体、退出信号、采样线程、嵌入、托盘。
BOOL CTaskBarDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    LoadConfig();
    m_w = CalcWidth();

    // 关键：必须用分层窗口，否则 Win11 的 XAML 任务栏会把 SetParent 上来的
    // 普通 GDI 子窗口整个吞掉（SetParent 成功但屏幕上什么都没有）
    ModifyStyleEx(0, WS_EX_TOOLWINDOW | WS_EX_LAYERED);

    RebuildFonts();

    m_dark = IsTaskbarDark();
    LogProcessRights();

    // 退出信号：允许任意进程（含非提升的脚本）通知本程序退出
    SECURITY_DESCRIPTOR sd;
    ::InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    ::SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{ sizeof(SECURITY_ATTRIBUTES), &sd, FALSE };
    m_hQuitEvent = ::CreateEventW(&sa, TRUE, FALSE, L"Local\\TrafficBar_Quit");

    // 采样放到后台线程，UI 线程只负责读快照和绘制
    StartSampler();

    // 重绘定时器固定 1 秒，采样节奏由线程自己控制
    SetTimer(TIMER_REDRAW, 1000, nullptr);
    SetTimer(TIMER_DOCK, 1000, nullptr);

    DockOnce();
    InitTray();
    return TRUE;
}

// ---------------------------------------------------------------------------
// 配置
// ---------------------------------------------------------------------------
void CTaskBarDlg::LoadConfig()
{
    const CString& ini = ConfigPath();
    m_showMask = ::GetPrivateProfileIntW(L"display", L"ShowMask", SHOW_DEFAULT, ini);
    m_intervalMs = ::GetPrivateProfileIntW(L"display", L"IntervalMs", 1000, ini);
    m_valueFontSize = ::GetPrivateProfileIntW(L"display", L"FontSize", 14, ini);
    m_rowGap = ::GetPrivateProfileIntW(L"display", L"RowGap", 0, ini);

    if (m_showMask == 0 || (m_showMask & SHOW_ALL) == 0)
        m_showMask = SHOW_DEFAULT;
    m_showMask &= SHOW_ALL;

    if (m_intervalMs < 250) m_intervalMs = 250;
    if (m_intervalMs > 10000) m_intervalMs = 10000;

    // 手填数值，夹到合法区间内：字号太小看不清，行间距太大文字会跑出窗口
    m_valueFontSize = ClampInt(m_valueFontSize, kFontSizeMin, kFontSizeMax);
    m_rowGap = ClampInt(m_rowGap, kRowGapMin, kRowGapMax);
}

void CTaskBarDlg::SaveConfig()
{
    const CString& ini = ConfigPath();
    CString v;
    v.Format(_T("%u"), m_showMask);
    ::WritePrivateProfileStringW(L"display", L"ShowMask", v, ini);
    v.Format(_T("%u"), m_intervalMs);
    ::WritePrivateProfileStringW(L"display", L"IntervalMs", v, ini);
    v.Format(_T("%d"), m_valueFontSize);
    ::WritePrivateProfileStringW(L"display", L"FontSize", v, ini);
    v.Format(_T("%d"), m_rowGap);
    ::WritePrivateProfileStringW(L"display", L"RowGap", v, ini);
}

// ---------------------------------------------------------------------------
// 后台采样
// ---------------------------------------------------------------------------
/// 包一层 SEH 保护硬件采样。
///
/// 必须放在独立的裸函数里：MSVC 不允许在「有对象需要析构」的函数中使用 __try
/// （C2712），而采样线程里有 CSingleLock 这类对象。这里不碰任何对象，才合法。
static bool SafeHwSample(CHardwareSampler* hw)
{
    __try
    {
        hw->Sample();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/// 采样线程体。
///
/// 这里做了两件 UI 线程不能做的事：
///   1. 把硬件采样隔离出去 —— LHM 遍历硬件树耗时不可控，驱动异常时能卡几百毫秒；
///   2. 用 SEH 兜住硬件模块的意外崩溃 —— 连续失败 kMaxHwFailures 次就停掉硬件部分，
///      宁可只显示网速，也不能让整个程序挂掉。
UINT AFX_CDECL CTaskBarDlg::SamplerProc(LPVOID p)
{
    auto* self = static_cast<CTaskBarDlg*>(p);
    int hwFailures = 0;
    bool hwDisabled = false;

    // 初始化只做一次（硬件模块初始化很慢，还会弹驱动安装提示）
    self->m_hw.Init();

    while (!self->m_stopSampler)
    {
        self->m_net.Sample();
        self->m_bat.Sample();

        if (!hwDisabled && self->m_hw.Available())
        {
            if (!SafeHwSample(&self->m_hw))
            {
                if (++hwFailures >= kMaxHwFailures)
                {
                    hwDisabled = true;
                    LogLine(_T("硬件采样连续异常，已停用硬件部分（网速不受影响）"));
                }
            }
            else
            {
                hwFailures = 0;
            }
        }

        SampleSnapshot s;
        s.txSpeed = self->m_net.TxSpeed();
        s.rxSpeed = self->m_net.RxSpeed();
        s.powerOnline = self->m_bat.PowerOnline();
        s.charging = self->m_bat.Charging();
        s.batteryPercent = self->m_bat.BatteryPercent();
        s.runtimeMin = self->m_bat.RuntimeMinutes();
        s.systemPowerW = self->m_bat.SystemPowerW();
        s.hwAvailable = self->m_hw.Available() && !hwDisabled;
        if (s.hwAvailable)
        {
            s.cpuTemp = self->m_hw.CpuTemp();
            s.cpuPower = self->m_hw.CpuPower();
            s.gpuTemp = self->m_hw.GpuTemp();
            s.gpuPower = self->m_hw.GpuPower();
        }

        {
            CSingleLock lock(&self->m_csSnapshot, TRUE);
            self->m_snap = s;
        }

        // 分段睡眠，让退出信号最多等 100ms
        const UINT interval = self->m_intervalMs;
        for (UINT waited = 0; waited < interval && !self->m_stopSampler; waited += 100)
            ::Sleep(100);
    }
    return 0;
}

void CTaskBarDlg::StartSampler()
{
    m_stopSampler = false;
    m_pSampler = AfxBeginThread(SamplerProc, this, THREAD_PRIORITY_BELOW_NORMAL,
        0, CREATE_SUSPENDED);
    if (m_pSampler != nullptr)
    {
        m_pSampler->m_bAutoDelete = FALSE;
        m_pSampler->ResumeThread();
    }
    else
    {
        LogLine(_T("采样线程创建失败，硬件数据将不可用"));
    }
}

void CTaskBarDlg::StopSampler()
{
    m_stopSampler = true;
    if (m_pSampler != nullptr)
    {
        ::WaitForSingleObject(m_pSampler->m_hThread, 3000);
        delete m_pSampler;
        m_pSampler = nullptr;
    }
}

// ---------------------------------------------------------------------------
// 布局
// ---------------------------------------------------------------------------
/// 各列宽度。列宽 = 标签宽度 + 数值宽度（含单位），两部分都随字号缩放。
/// 只按数值缩放是不够的：小字号时标签「CPU」占的固定宽度会把数值和单位挤出去，
/// 表现为「100 WGPU」这种串列。
CTaskBarDlg::ColumnWidths CTaskBarDlg::GetColumnWidths() const
{
    const int vs = ClampInt(m_valueFontSize, kFontSizeMin, kFontSizeMax);
    const double kv = vs / 14.0;          // 数值字号系数（14px 为基准）
    const double kl = (vs * 0.72) / 10.0; // 标签按数值的 72% 走，10px 为基准

    const int labelPart = static_cast<int>(26 * kl);
    // 数值最宽是 3 位数（如 108）再跟一个单位字母，再加 3px 间隙。
    // 系数留足余量，否则小字号下单位字母会压到下一列的标签上（108 WGPU 那种）。
    const int valuePart = static_cast<int>(46 * kv);

    ColumnWidths cw;
    cw.net = static_cast<int>(64 * kv);          // 网速没有标签，只有文本
    cw.cpu = labelPart + valuePart;
    cw.gpu = labelPart + valuePart;
    cw.sys = labelPart + static_cast<int>(56 * kv);
    return cw;
}

/// 标签区宽度（随标签字号缩放，和 GetColumnWidths 保持同一套系数）
int CTaskBarDlg::GetLabelWidth() const
{
    const double labelSize = ClampInt(m_valueFontSize, kFontSizeMin, kFontSizeMax) * 0.72;
    return static_cast<int>(26 * labelSize / 10.0);
}

/// 按启用的显示项算窗口宽度。
int CTaskBarDlg::CalcWidth() const
{
    const ColumnWidths cw = GetColumnWidths();
    int w = 4;
    if (m_showMask & SHOW_NET) w += cw.net;
    if (m_showMask & SHOW_CPU) w += cw.cpu;
    if (m_showMask & SHOW_GPU) w += cw.gpu;
    if (m_showMask & (SHOW_SYS | SHOW_BAT)) w += cw.sys;
    w += 4;
    return (w < 40) ? 40 : w;
}

/// 按当前字号档位重建三个字体。
/// 标签用雅黑（灰色小字），数值和网速用 Consolas 粗体（等宽，位数变化不跳）。
void CTaskBarDlg::RebuildFonts()
{
    if (m_fontLabel.GetSafeHandle() != nullptr)
        m_fontLabel.DeleteObject();
    if (m_fontValue.GetSafeHandle() != nullptr)
        m_fontValue.DeleteObject();
    if (m_fontNet.GetSafeHandle() != nullptr)
        m_fontNet.DeleteObject();

    // 用户只填数值字号，标签取 72%、网速取 93%，保持原来的观感比例
    const int vs = ClampInt(m_valueFontSize, kFontSizeMin, kFontSizeMax);
    const int ls = static_cast<int>(vs * 0.72 + 0.5);
    const int ns = static_cast<int>(vs * 0.93 + 0.5);

    m_fontLabel.CreateFont(-ls, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, _T("Microsoft YaHei UI"));
    m_fontValue.CreateFont(-vs, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, _T("Consolas"));
    m_fontNet.CreateFont(-ns, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, _T("Consolas"));
}

// ---------------------------------------------------------------------------
// 托盘
// ---------------------------------------------------------------------------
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

// ---------------------------------------------------------------------------
// 消息处理
// ---------------------------------------------------------------------------
/// 定时器：只做「取快照 + 重绘」和定位，采样在工作线程里跑。
void CTaskBarDlg::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == TIMER_REDRAW)
    {
        {
            CSingleLock lock(&m_csSnapshot, TRUE);
            m_view = m_snap;      // 拷一份出来再画，避免绘制期间被改写
        }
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
    KillTimer(TIMER_REDRAW);
    KillTimer(TIMER_DOCK);
    StopSampler();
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
    // 两排各占 (H - gap)/2，第一排贴上边、第二排贴下边。
    // 这样 gap 变大时两排各自变矮但都不越界，不会像「整体平移」那样把字顶出窗口。
    const int rowH = (H - m_rowGap) / 2;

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

    const ColumnWidths cw = GetColumnWidths();
    const int labelW = GetLabelWidth();
    CFont* oldFont = dc.GetCurrentFont();

    // 第一排顶到上边，第二排顶到下边；中间自然留出 m_rowGap 的空隙
    auto rowY = [&](int row) -> int
    {
        return (row == 0) ? 0 : (H - rowH);
    };

    // 温度色阶：>=85 红，>=70 橙，其余用前景色
    auto heat = [&](float t, COLORREF normal) -> COLORREF
    {
        if (t >= 85.0f) return colHot;
        if (t >= 70.0f) return colWarm;
        return normal;
    };

    // 标签 + 数值 + 单位（单位用灰色小字跟在数值后）
    auto cell = [&](int x, int colW, int row, const CString& label, const CString& value,
        const CString& unit, COLORREF color)
    {
        const int y = rowY(row);

        CRect rcLabel(x, y, x + labelW - 4, y + rowH);
        dc.SelectObject(&m_fontLabel);
        dc.SetTextColor(colDim);
        dc.DrawText(label, &rcLabel, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        dc.SelectObject(&m_fontValue);
        dc.SetTextColor(color);
        CRect rcValue(x + labelW, y, x + colW, y + rowH);
        dc.DrawText(value, &rcValue, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        if (!unit.IsEmpty())
        {
            const CSize vs = dc.GetTextExtent(value);
            CRect rcUnit(x + labelW + vs.cx + 3, y, x + colW, y + rowH);
            dc.SelectObject(&m_fontLabel);
            dc.SetTextColor(colDim);
            dc.DrawText(unit, &rcUnit, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    };

    // 按启用项依次排布，隐藏的项不占位置
    int x = 4;

    if (m_showMask & SHOW_NET)
    {
        auto netCell = [&](int row, LPCTSTR arrow, double bps, COLORREF color)
        {
            CString s(arrow);
            s += FormatSpeedShort(bps);
            const int y = rowY(row);
            CRect r(x, y, x + cw.net, y + rowH);
            dc.SelectObject(&m_fontNet);
            dc.SetTextColor(color);
            dc.DrawText(s, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        };
        netCell(0, _T("↑"), m_view.txSpeed, colUp);
        netCell(1, _T("↓"), m_view.rxSpeed, colDown);
        x += cw.net;
    }

    if (m_showMask & SHOW_CPU)
    {
        cell(x, cw.cpu, 0, _T("CPU"), FormatPowerNum(m_view.cpuPower), _T("W"), colFg);
        cell(x, cw.cpu, 1, _T("CPU"), FormatTempNum(m_view.cpuTemp), _T("°C"),
            heat(m_view.cpuTemp, colFg));
        x += cw.cpu;
    }

    if (m_showMask & SHOW_GPU)
    {
        cell(x, cw.gpu, 0, _T("GPU"), FormatPowerNum(m_view.gpuPower), _T("W"), colFg);
        cell(x, cw.gpu, 1, _T("GPU"), FormatTempNum(m_view.gpuTemp), _T("°C"),
            heat(m_view.gpuTemp, colFg));
        x += cw.gpu;
    }

    if (m_showMask & (SHOW_SYS | SHOW_BAT))
    {
        if (m_showMask & SHOW_SYS)
        {
            // 整机功耗：放电时用电芯实测放电功率，插电时回退到 CPU+GPU 相加
            double totalW = -1.0;
            if (!m_view.powerOnline && m_view.systemPowerW > 0)
            {
                totalW = m_view.systemPowerW;
            }
            else
            {
                const double cpuW = m_view.cpuPower;
                const double gpuW = m_view.gpuPower;
                if (cpuW > 0 || gpuW > 0)
                    totalW = (cpuW > 0 ? cpuW : 0) + (gpuW > 0 ? gpuW : 0);
            }
            cell(x, cw.sys, 0, _T("整机"), FormatPowerNum(totalW), _T("W"), colFg);
        }

        if (m_showMask & SHOW_BAT)
        {
            // 电池：接着电显示 AC，脱电显示剩余续航
            CString batText;
            COLORREF batColor = colFg;
            if (m_view.powerOnline || m_view.charging)
            {
                batText = _T("AC");
            }
            else
            {
                const int m = m_view.runtimeMin;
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
            cell(x, cw.sys, 1, _T("电池"), batText, _T(""), batColor);
        }
        x += cw.sys;
    }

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
        m_dibW = w;
        m_dibH = h;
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

/// 关于：版本号 + 项目地址
void CTaskBarDlg::ShowAbout()
{
    CString msg;
    msg.Format(_T("TrafficBar  任务栏硬件监控\n\n")
        _T("版本 %d.%d.%d\n\n")
        _T("https://github.com/mavis007/TrafficBar\n\n")
        _T("基于 OpenHardwareMonitorApi / LibreHardwareMonitor\n")
        _T("GPL-3.0 License"),
        VER_MAJOR, VER_MINOR, VER_PATCH);
    ::MessageBox(GetSafeHwnd(), msg, _T("关于 TrafficBar"), MB_OK | MB_ICONINFORMATION);
}

/// 右键菜单：显示项开关、刷新间隔、开机自启、关于、退出。
/// 菜单弹出前要 SetForegroundWindow，否则点菜单外面时菜单不消失。
void CTaskBarDlg::ShowTrayMenu(CPoint pt)
{
    CMenu menu;
    menu.CreatePopupMenu();

    CMenu showMenu;
    showMenu.CreatePopupMenu();
    showMenu.AppendMenu(MF_STRING, IDM_SHOW_NET, _T("网速"));
    showMenu.AppendMenu(MF_STRING, IDM_SHOW_CPU, _T("CPU"));
    showMenu.AppendMenu(MF_STRING, IDM_SHOW_GPU, _T("GPU"));
    showMenu.AppendMenu(MF_STRING, IDM_SHOW_SYS, _T("整机功耗"));
    showMenu.AppendMenu(MF_STRING, IDM_SHOW_BAT, _T("电池"));
    showMenu.CheckMenuItem(IDM_SHOW_NET, (m_showMask & SHOW_NET) ? MF_CHECKED : MF_UNCHECKED);
    showMenu.CheckMenuItem(IDM_SHOW_CPU, (m_showMask & SHOW_CPU) ? MF_CHECKED : MF_UNCHECKED);
    showMenu.CheckMenuItem(IDM_SHOW_GPU, (m_showMask & SHOW_GPU) ? MF_CHECKED : MF_UNCHECKED);
    showMenu.CheckMenuItem(IDM_SHOW_SYS, (m_showMask & SHOW_SYS) ? MF_CHECKED : MF_UNCHECKED);
    showMenu.CheckMenuItem(IDM_SHOW_BAT, (m_showMask & SHOW_BAT) ? MF_CHECKED : MF_UNCHECKED);

    CMenu intervalMenu;
    intervalMenu.CreatePopupMenu();
    intervalMenu.AppendMenu(MF_STRING, IDM_INTERVAL_1S, _T("1 秒"));
    intervalMenu.AppendMenu(MF_STRING, IDM_INTERVAL_2S, _T("2 秒"));
    intervalMenu.AppendMenu(MF_STRING, IDM_INTERVAL_5S, _T("5 秒"));
    const UINT curInterval = (m_intervalMs >= 5000) ? IDM_INTERVAL_5S
        : (m_intervalMs >= 2000) ? IDM_INTERVAL_2S : IDM_INTERVAL_1S;
    intervalMenu.CheckMenuRadioItem(IDM_INTERVAL_1S, IDM_INTERVAL_5S, curInterval, MF_BYCOMMAND);

    CString fontLabel, gapLabel;
    fontLabel.Format(_T("字体大小... (%d)"), m_valueFontSize);
    gapLabel.Format(_T("行间距... (%d)"), m_rowGap);

    menu.AppendMenu(MF_POPUP, reinterpret_cast<UINT_PTR>(showMenu.GetSafeHmenu()), _T("显示项"));
    menu.AppendMenu(MF_POPUP, reinterpret_cast<UINT_PTR>(intervalMenu.GetSafeHmenu()), _T("刷新间隔"));
    menu.AppendMenu(MF_STRING, IDM_FONT_SIZE, fontLabel);
    menu.AppendMenu(MF_STRING, IDM_GAP_SET, gapLabel);
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, IDM_AUTOSTART, _T("开机自启动"));
    menu.CheckMenuItem(IDM_AUTOSTART, IsAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED);
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, IDM_ABOUT, _T("关于"));
    menu.AppendMenu(MF_STRING, IDM_EXIT, _T("退出"));

    ::SetForegroundWindow(GetSafeHwnd());
    UINT cmd = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, this);

    // 子菜单句柄由 popup 菜单自己管理，TrackPopupMenu 返回后再分离，避免重复销毁
    menu.Detach();
    showMenu.Detach();
    intervalMenu.Detach();

    bool needRelayout = false;
    switch (cmd)
    {
    case IDM_SHOW_NET:
    case IDM_SHOW_CPU:
    case IDM_SHOW_GPU:
    case IDM_SHOW_SYS:
    case IDM_SHOW_BAT:
    {
        UINT bit = (cmd == IDM_SHOW_NET) ? SHOW_NET
            : (cmd == IDM_SHOW_CPU) ? SHOW_CPU
            : (cmd == IDM_SHOW_GPU) ? SHOW_GPU
            : (cmd == IDM_SHOW_SYS) ? SHOW_SYS : SHOW_BAT;
        // 至少留一项，不然窗口变成一条空条
        if ((m_showMask & ~bit) == 0)
            break;
        m_showMask ^= bit;
        needRelayout = true;
        break;
    }
    case IDM_INTERVAL_1S: m_intervalMs = 1000; break;
    case IDM_INTERVAL_2S: m_intervalMs = 2000; break;
    case IDM_INTERVAL_5S: m_intervalMs = 5000; break;
    case IDM_FONT_SIZE:
    {
        CString prompt;
        prompt.Format(_T("数值字号（%d-%d，当前 %d）\n标签取 72%%、网速取 93%% 自动跟随"),
            kFontSizeMin, kFontSizeMax, m_valueFontSize);
        CInputDlg dlg(this, _T("字体大小"), prompt, m_valueFontSize);
        if (dlg.DoModal() == IDOK)
        {
            m_valueFontSize = ClampInt(dlg.m_value, kFontSizeMin, kFontSizeMax);
            RebuildFonts();
            needRelayout = true;
        }
        break;
    }
    case IDM_GAP_SET:
    {
        CString prompt;
        prompt.Format(_T("两排间距像素（%d 到 %d，当前 %d）\n0 为标准，负数更紧凑，正数拉开"),
            kRowGapMin, kRowGapMax, m_rowGap);
        CInputDlg dlg(this, _T("行间距"), prompt, m_rowGap);
        if (dlg.DoModal() == IDOK)
        {
            m_rowGap = ClampInt(dlg.m_value, kRowGapMin, kRowGapMax);
            needRelayout = true;
        }
        break;
    }
    case IDM_AUTOSTART:
        SetAutoStart(!IsAutoStartEnabled());
        break;
    case IDM_ABOUT:
        ShowAbout();
        return;
    case IDM_EXIT:
        RemoveTray();
        ::PostQuitMessage(0);
        return;
    default:
        return;
    }

    SaveConfig();
    if (needRelayout)
    {
        m_w = CalcWidth();
        m_lastWidth = -1;      // 强制 DockOnce 重新定位
        DockOnce();
    }
    UpdateLayered();
}
