// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  TaskBarDlg.h —— 任务栏窗口声明：嵌入、绘制、托盘菜单、退出信号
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
#pragma once

#include "NetSampler.h"
#include "BatterySampler.h"
#include "HardwareSampler.h"

/// 托盘图标的回调消息
#define WM_TRAYICON (WM_APP + 1)

/// 显示项位掩码
enum : UINT
{
    SHOW_NET = 1u << 0,    ///< 上下行网速
    SHOW_SYS = 1u << 1,    ///< 整机功耗
    SHOW_BAT = 1u << 2,    ///< 电池
    SHOW_CPU = 1u << 3,    ///< CPU 温度/功耗
    SHOW_GPU = 1u << 4,    ///< GPU 温度/功耗
    SHOW_ALL = SHOW_NET | SHOW_SYS | SHOW_BAT | SHOW_CPU | SHOW_GPU,
    SHOW_DEFAULT = SHOW_NET | SHOW_SYS | SHOW_BAT,
};

/// 32 位自上而下 DIB（用于逐像素 alpha 合成）
class CDib32
{
public:
    CDib32() = default;
    ~CDib32() { Destroy(); }
    CDib32(const CDib32&) = delete;
    CDib32& operator=(const CDib32&) = delete;

    bool Create(int w, int h);
    void Destroy();

    HDC Dc() const { return m_dc; }
    void* Bits() const { return m_bits; }
    bool Matches(int w, int h) const { return m_dc != nullptr && m_w == w && m_h == h; }

private:
    HDC m_dc{};
    HBITMAP m_bmp{};
    HBITMAP m_old{};
    void* m_bits{};
    int m_w{};
    int m_h{};
};

/// 任务栏监控条。
/// 踩过的坑（都别再犯）：
///   1. 必须 WS_EX_LAYERED，否则 Win11 的 XAML 任务栏会把 GDI 子窗口整个吞掉；
///   2. CDialogEx::Create 内部已经触发 OnInitDialog，之后绝不能再 SetWindowPos 挪窗口；
///   3. 只 SetParent，绝不把样式改成 WS_CHILD；
///   4. 色键抠像会让文字边缘糊一圈粉边，改用 UpdateLayeredWindow 逐像素 alpha。
class CTaskBarDlg : public CDialogEx
{
public:
    CTaskBarDlg();
    ~CTaskBarDlg() override;

    BOOL Create();

protected:
    virtual BOOL OnInitDialog() override;
    virtual void OnOK() override {}
    virtual void OnCancel() override {}

    afx_msg void OnPaint();
    afx_msg void OnTimer(UINT_PTR nIDEvent);
    afx_msg void OnDestroy();
    afx_msg void OnRButtonUp(UINT nFlags, CPoint point);
    afx_msg LRESULT OnTrayIcon(WPARAM wParam, LPARAM lParam);
    DECLARE_MESSAGE_MAP()

private:
    void DockOnce();
    void DrawContent(CDC& dc, const CRect& rc, bool maskOnly);
    void UpdateLayered();
    void InitTray();
    void RemoveTray();
    void ShowTrayMenu(CPoint pt);

    CNetSampler m_net;
    CBatterySampler m_bat;
    CHardwareSampler m_hw;

    HWND m_hTaskbar{};
    int m_lastNotifyW{ INT_MIN };
    int m_lastTrayTop{ INT_MIN };
    int m_lastTrayHeight{ INT_MIN };
    int m_lastWidth{ -1 };

    UINT m_showMask{ SHOW_DEFAULT };
    bool m_dark{ true };
    bool m_trayAdded{ false };
    NOTIFYICONDATA m_nid{};
    HANDLE m_hQuitEvent{};

    CFont m_fontLabel;
    CFont m_fontValue;
    CFont m_fontNet;

    CDib32 m_dibColor;
    CDib32 m_dibMask;

    int m_w{ 266 };
    int m_h{ 46 };

    static const UINT_PTR TIMER_SAMPLE = 1;
    static const UINT_PTR TIMER_DOCK = 2;
    static const UINT TRAYICON_ID = 1;
};
