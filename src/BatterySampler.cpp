// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  BatterySampler.cpp —— 电池状态、放电/充电功率、剩余续航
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
#include "BatterySampler.h"

#include <PowrProf.h>
#pragma comment(lib, "powrprof.lib")

/// 采样一次电池状态。
///
/// 同时用了两个 API，各有分工：
///   · GetSystemPowerStatus —— 快，能拿到是否接交流电、电量百分比、有没有电池；
///   · CallNtPowerInformation(SystemBatteryState) —— 慢一点，但能拿到
///     Rate（放电/充电功率，单位毫瓦）和 EstimatedTime（剩余续航，单位秒），
///     这两个数是算整机功耗和续航显示的唯一来源。
///
/// 注意 Rate 声明成 ULONG 却有符号语义：放电为正、充电为负（补码），
/// 直接当无符号用会把「充电 80W」显示成「4294 W」。
void CBatterySampler::Sample()
{
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps))
    {
        m_powerOnline = (sps.ACLineStatus == 1);
        m_batteryPercent = (sps.BatteryLifePercent <= 100) ? static_cast<int>(sps.BatteryLifePercent) : -1;
        // BatteryFlag 128 = 无电池
        m_hasBattery = ((sps.BatteryFlag & 128) == 0);
    }

    SYSTEM_BATTERY_STATE sbs{};
    if (CallNtPowerInformation(SystemBatteryState, nullptr, 0, &sbs, sizeof(sbs)) == 0)
    {
        m_hasBattery = (sbs.BatteryPresent != FALSE);
        // Rate 是 ULONG 但语义是有符号毫瓦：放电为正、充电为负（补码）
        m_rateMw = static_cast<double>(static_cast<LONG>(sbs.Rate));
        m_charging = (sbs.Charging != FALSE);
        // EstimatedTime 单位是秒，为 0 或极大值都当作无法估算
        if (sbs.EstimatedTime > 0 && sbs.EstimatedTime < 86400)
            m_runtimeMin = static_cast<int>(sbs.EstimatedTime / 60);
        else
            m_runtimeMin = -1;
        if (sbs.AcOnLine)
            m_powerOnline = true;
    }
    else
    {
        m_rateMw = 0;
    }
}

/// 整机功耗（瓦）。
/// 只有脱电时才准：这时电池放电速率约等于整机功率（ACPI 实测，最靠谱）。
/// 插电时电池不放电，这个值拿不到，调用方应改用 CPU+GPU 相加做近似。
double CBatterySampler::SystemPowerW() const
{
    // 插电时电池不放电，拿不到整机功耗；只有脱电才有意义
    if (!m_hasBattery || m_powerOnline)
        return -1.0;
    if (m_rateMw <= 0)
        return -1.0;
    return m_rateMw / 1000.0;
}

/// 电池的一句话状态：无电池 / AC / 充电xxW / 满 / 78%。
/// 当前主界面用的是「剩余续航」而不是这个文本，这里保留给需要简短状态的场景。
CString CBatterySampler::StatusText() const
{
    CString s;
    if (!m_hasBattery)
    {
        s = m_powerOnline ? _T("AC") : _T("--");
        return s;
    }
    if (m_powerOnline)
    {
        // 接着电：充电中显示充电功率，充满显示"满"
        if (m_rateMw < 0 && m_rateMw > -100000)
            s.Format(_T("充电%.0fW"), -m_rateMw / 1000.0);
        else if (m_batteryPercent >= 100)
            s = _T("满");
        else
            s = _T("AC");
        return s;
    }
    if (m_batteryPercent >= 0)
        s.Format(_T("%d%%"), m_batteryPercent);
    else
        s = _T("电池");
    return s;
}
