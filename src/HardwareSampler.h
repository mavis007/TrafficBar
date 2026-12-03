// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  HardwareSampler.h —— CPU/GPU 温度功耗采样器声明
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

#include <memory>
#include <string>
#include <map>

/// 复刻 OpenHardwareMonitorApi 的纯虚接口（不改原作者头文件，
/// 避免它的 __declspec(dllimport) 声明把链接依赖带进来）
namespace OHM
{
    class IMonitor
    {
    public:
        virtual void GetHardwareInfo() = 0;
        virtual float CpuTemperature() = 0;
        virtual float CpuPower() = 0;
        virtual float GpuPower() = 0;
        virtual float GpuTemperature() = 0;
        virtual float HDDTemperature() = 0;
        virtual float MainboardTemperature() = 0;
        virtual float GpuUsage() = 0;
        virtual float CpuFreq() = 0;
        virtual float CpuUsage() = 0;
        virtual const std::map<std::wstring, float>& AllHDDTemperature() = 0;
        virtual const std::map<std::wstring, float>& AllCpuTemperature() = 0;
        virtual const std::map<std::wstring, float>& AllHDDUsage() = 0;
        virtual void SetCpuEnable(bool) = 0;
        virtual void SetGpuEnable(bool) = 0;
        virtual void SetHddEnable(bool) = 0;
        virtual void SetMainboardEnable(bool) = 0;
    };
}

/// CPU/GPU 温度与功耗采样。
/// 数据来自 OpenHardwareMonitorApi.dll（C++/CLI，内部走内核驱动读 MSR），
/// 必须有管理员权限；拿不到就整体降级，不影响网速/电池显示。
class CHardwareSampler
{
public:
    ~CHardwareSampler();

    /// 加载 DLL 并创建实例；失败时 Available() 为 false，LastError() 给出原因
    void Init();
    /// 拉一次数据（失败不会抛异常，只会让数值保持 -1）
    void Sample();
    void Shutdown();

    bool Available() const { return m_available; }
    float CpuTemp() const { return m_cpuTemp; }
    float CpuPower() const { return m_cpuPower; }
    float GpuTemp() const { return m_gpuTemp; }
    float GpuPower() const { return m_gpuPower; }
    const CString& LastError() const { return m_lastError; }

private:
    /// 检测到 PawnIO 缺失时，用随包的 PawnIO.sys 自动安装驱动
    bool TryInstallPawnIODriver();

    typedef std::shared_ptr<OHM::IMonitor>(__cdecl* FnCreate)();
    typedef std::wstring(__cdecl* FnError)();
    typedef const wchar_t*(__cdecl* FnTree)();

    HMODULE m_dll{};
    std::shared_ptr<OHM::IMonitor> m_inst;
    FnCreate m_create{};
    FnTree m_getTree{};
    bool m_treeLogged{};
    bool m_available{};
    float m_cpuTemp{};
    float m_cpuPower{};
    float m_gpuTemp{};
    float m_gpuPower{};
    CString m_lastError;
};
