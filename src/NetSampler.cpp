// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  NetSampler.cpp —— 网速采样：GetIfTable2 64 位计数器差分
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
#include "NetSampler.h"

#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")

/// 采样一次网速。
///
/// 做法是累加所有「物理」网卡收发字节，和上一帧做差再除以真实间隔。
/// 几个必须注意的点：
///   1. 用 GetIfTable2 而不是 GetIfTable：前者是 64 位计数器，
///      千兆以上的流量用 32 位计数会在几秒内回绕，算出离谱的负数；
///   2. 间隔用 GetTickCount64 实测，不用定时器标称的 1000ms —— 系统繁忙时
///      定时器会漂移，用固定值会让速度忽高忽低；
///   3. 第一帧 m_lastTick 为 0，只记录基线不计算，所以启动瞬间显示 0。
void CNetSampler::Sample()
{
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || table == nullptr)
        return;

    ULONGLONG rx = 0, tx = 0;

    for (ULONG i = 0; i < table->NumEntries; i++)
    {
        const MIB_IF_ROW2& row = table->Table[i];

        // 只统计已连接的网卡，断开的接口保留着上次的累计值，算进去会抖动
        if (row.OperStatus != IfOperStatusUp) continue;
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.Type == IF_TYPE_TUNNEL) continue;

        // WFP / QoS / Virtual 过滤层与物理网卡共享计数器，全部累加会重复计算
        // （实测会放大 5～7 倍）。这些伪接口的别名里一定带下面这些字样。
        CString alias(row.Alias);
        if (alias.Find(_T("Filter")) >= 0 ||
            alias.Find(_T("WFP")) >= 0 ||
            alias.Find(_T("QoS")) >= 0 ||
            alias.Find(_T("Virtual")) >= 0 ||
            alias.Find(_T("LightWeight")) >= 0)
            continue;

        rx += row.InOctets;
        tx += row.OutOctets;
    }

    FreeMibTable(table);

    ULONGLONG now = GetTickCount64();
    if (m_lastTick != 0 && now > m_lastTick)
    {
        double dt = (now - m_lastTick) / 1000.0;
        // 间隔过小时差值除以接近 0 的 dt 会炸出天文数字，直接跳过这一帧
        if (dt > 0.1)
        {
            m_rxSpeed = static_cast<double>(rx - m_lastRx) / dt;
            m_txSpeed = static_cast<double>(tx - m_lastTx) / dt;
        }
    }
    m_lastRx = rx;
    m_lastTx = tx;
    m_lastTick = now;
}
