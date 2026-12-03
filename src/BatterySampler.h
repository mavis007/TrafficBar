// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  BatterySampler.h —— 电池与整机功耗采样器声明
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

/// 电池 / 整机功耗采样（powrprof + GetSystemPowerStatus）
class CBatterySampler
{
public:
    void Sample();

    bool PowerOnline() const { return m_powerOnline; }      ///< 是否接着交流电
    bool HasBattery() const { return m_hasBattery; }
    bool Charging() const { return m_charging; }            ///< 是否正在充电
    int BatteryPercent() const { return m_batteryPercent; } ///< 0~100，未知为 -1
    int RuntimeMinutes() const { return m_runtimeMin; }    ///< 剩余续航分钟，未知为 -1

    /// 电池侧功率（W）：>0 放电，<0 充电，0 无流动
    double BatteryPowerW() const { return m_rateMw / 1000.0; }

    /// 整机功耗（W）：只有脱电时才能由电池放电速率反推；插电/无电池返回 -1
    double SystemPowerW() const;

    /// 电池一句话状态，例如 "78%" / "AC" / "满"
    CString StatusText() const;

private:
    double m_rateMw{};
    bool m_powerOnline{};
    bool m_hasBattery{};
    bool m_charging{};
    int m_batteryPercent{ -1 };
    int m_runtimeMin{ -1 };
};
