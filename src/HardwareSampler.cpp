// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  HardwareSampler.cpp —— 加载 OpenHardwareMonitorApi.dll 取温度功耗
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
#include "HardwareSampler.h"

CHardwareSampler::~CHardwareSampler()
{
    Shutdown();
}

/// 加载硬件监控组件并创建实例。
///
/// OpenHardwareMonitorApi.dll 是个 C++/CLI 包装层，底层是 .NET 的
/// LibreHardwareMonitorLib（靠内核驱动读 MSR 拿温度和功耗），所以：
///   · 它导出的 CreateInstance 是 C++ 修饰名，必须用 GetProcAddress 取；
///   · 失败时不会抛异常，而是返回空指针，真正原因要用 GetErrorMessage 取；
///   · 缺 .NET 程序集时这里会静默失败，日志里记的就是那句「未能加载
///     文件或程序集 XXX」，据此补齐 bin\ 里的 DLL 即可。
void CHardwareSampler::Init()
{
    // 强制从 exe 所在目录加载，别被 PATH 里同名 DLL 顶掉
    TCHAR exeDir[MAX_PATH]{};
    ::GetModuleFileName(nullptr, exeDir, MAX_PATH);
    CString dllPath(exeDir);
    int slash = dllPath.ReverseFind(_T('\\'));
    if (slash > 0)
        dllPath = dllPath.Left(slash + 1);

    // 依赖放在 bin\ 子目录；找不到再退回 exe 同目录（兼容旧的平铺部署）
    CString dllFile = dllPath + _T("bin\\OpenHardwareMonitorApi.dll");
    if (::GetFileAttributes(dllFile) == INVALID_FILE_ATTRIBUTES)
        dllFile = dllPath + _T("OpenHardwareMonitorApi.dll");

    m_dll = ::LoadLibrary(dllFile);
    if (m_dll == nullptr)
    {
        m_lastError.Format(_T("加载 DLL 失败 err=%lu 路径=%s"), ::GetLastError(), (LPCTSTR)dllFile);
        LogLine(m_lastError);
        return;
    }

    m_create = reinterpret_cast<FnCreate>(::GetProcAddress(m_dll,
        "?CreateInstance@OpenHardwareMonitorApi@@YA?AV?$shared_ptr@VIOpenHardwareMonitor@OpenHardwareMonitorApi@@@std@@XZ"));
    if (m_create == nullptr)
    {
        m_lastError = _T("DLL 里找不到 CreateInstance");
        LogLine(m_lastError);
        return;
    }

    m_inst = m_create();
    if (!m_inst)
    {
        FnError ferr = reinterpret_cast<FnError>(::GetProcAddress(m_dll,
            "?GetErrorMessage@OpenHardwareMonitorApi@@YA?AV?$basic_string@_WU?$char_traits@_W@std@@V?$allocator@_W@2@@std@@XZ"));
        if (ferr)
        {
            std::wstring e = ferr();
            m_lastError = CString(_T("CreateInstance 返回空：")) + e.c_str();
        }
        else
        {
            m_lastError = _T("CreateInstance 返回空");
        }
        LogLine(m_lastError);
        return;
    }

    m_inst->SetCpuEnable(true);
    m_inst->SetGpuEnable(true);
    m_available = true;
    LogLine(L"CHardwareSampler 初始化成功");
}

/// 拉一次数据。GetHardwareInfo 内部会遍历所有传感器并刷新值，
/// 之后四个 getter 才是本次采样结果；没初始化成功就直接返回，
/// 让上层显示 "--" 而不是拿旧值冒充。
void CHardwareSampler::Sample()
{
    if (!m_available || !m_inst)
        return;
    m_inst->GetHardwareInfo();
    m_cpuTemp = m_inst->CpuTemperature();
    m_cpuPower = m_inst->CpuPower();
    m_gpuTemp = m_inst->GpuTemperature();
    m_gpuPower = m_inst->GpuPower();

    // 每 30 次采样（约 30 秒）记一行，方便用户反馈「某个平台读不到传感器」时定位：
    // 四项全是 -1 说明整轮采集失败；只有 GPU 项是 -1 说明只有显卡没识别到。
    static int tick = 0;
    if ((tick++ % 30) == 0)
    {
        CString msg;
        msg.Format(_T("HW cpu=%.1fC/%.1fW gpu=%.1fC/%.1fW"),
            m_cpuTemp, m_cpuPower, m_gpuTemp, m_gpuPower);
        LogLine(msg);
    }
}


/// 释放托管实例。
/// 特意不调 FreeLibrary：这是混合程序集，托管对象还活着时卸载 DLL
/// 容易在进程退出阶段崩溃，交给系统统一回收更安全。
void CHardwareSampler::Shutdown()
{
    m_available = false;
    m_inst.reset();
    m_create = nullptr;
    if (m_dll)
    {
        // DLL 不主动 FreeLibrary：混合程序集在托管对象还活着时卸载容易炸，
        // 让进程退出时系统统一回收
        m_dll = nullptr;
    }
}
