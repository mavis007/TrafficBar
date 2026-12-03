// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  NetSampler.h —— 网速采样器声明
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

/// 网速采样：GetIfTable2 + 实测间隔差分
class CNetSampler
{
public:
    void Sample();

    double TxSpeed() const { return m_txSpeed; }
    double RxSpeed() const { return m_rxSpeed; }

private:
    ULONGLONG m_lastRx{};
    ULONGLONG m_lastTx{};
    ULONGLONG m_lastTick{};
    double m_txSpeed{};
    double m_rxSpeed{};
};
