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

#include <winsvc.h>   // OpenSCManager / OpenService：检测 PawnIO 驱动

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
/// 检测 PawnIO 内核驱动是否已安装。
///
/// LibreHardwareMonitor 0.9.5 起改用 PawnIO 读 MSR（不再自带 WinRing0），
/// 而它的发布包里**不含驱动安装程序**。缺这个驱动时采集不会报错，
/// 只会静默返回 0 —— 现象就是「温度功耗全是 0 或 --」，极难排查。
/// 所以启动时主动查一下，缺了就在日志里写清楚。
static bool IsPawnIODriverPresent()
{
    SC_HANDLE scm = ::OpenSCManager(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr)
        return false;
    SC_HANDLE svc = ::OpenService(scm, _T("PawnIO"), SERVICE_QUERY_STATUS);
    const bool present = (svc != nullptr);
    if (svc != nullptr)
        ::CloseServiceHandle(svc);
    ::CloseServiceHandle(scm);
    return present;
}

/// 取 exe 所在目录（带尾部反斜杠）
static CString ExeDirectory()
{
    TCHAR path[MAX_PATH]{};
    ::GetModuleFileName(nullptr, path, MAX_PATH);
    CString dir(path);
    const int slash = dir.ReverseFind(_T('\\'));
    return (slash > 0) ? dir.Left(slash + 1) : dir;
}

/// 安装 PawnIO 驱动（绿色方式，不需要运行官方安装程序）。
///
/// 复刻官方安装程序做的那三件事，缺一不可：
///   1. 把 PawnIO.sys 放到固定位置 —— 服务路径写死在注册表里，程序目录被移动就失效；
///   2. 注册内核驱动服务并启动 —— 驱动加载后才会创建设备 \Device\PawnIO；
///   3. 写 Uninstall\PawnIO 的 DisplayVersion —— LHM 就是靠读这个键判断"已安装"的。
///
/// 必须使用带 WHQL 内嵌签名的 2.0.1 驱动。2.2.0 的 WHQL 签名放在 .cat 文件里，
/// 直接注册服务会被系统拒绝（实测错误 1275：此驱动程序被阻止加载）。
///
/// 装完需要重启程序：LHM 的 PawnIo.Version 是静态属性，首次访问时就缓存了
/// "未安装" 的结果，不重启不会重新探测。
bool CHardwareSampler::TryInstallPawnIODriver()
{
    // 驱动随包分发时叫 PawnIO.dat 而不是 .sys。
    // 原因：OneDrive 会把 .sys 内核驱动判定为恶意文件并拒绝同步（甚至连带移除同目录文件），
    // 杀软对 .sys 的扫描也更激进。改个扩展名，文件内容一个字节不变，只是同步时不被当成驱动。
    // 安装时再复制成真正的 PawnIO.sys。
    const CString srcDat = ExeDirectory() + _T("PawnIO.dat");
    const CString srcSys = ExeDirectory() + _T("PawnIO.sys");
    CString srcFile;
    if (::GetFileAttributes(srcDat) != INVALID_FILE_ATTRIBUTES)
        srcFile = srcDat;
    else if (::GetFileAttributes(srcSys) != INVALID_FILE_ATTRIBUTES)
        srcFile = srcSys;   // 兼容旧版直接把 .sys 放程序目录的布局
    else
    {
        LogLine(_T("程序目录下没有 PawnIO.dat，跳过自动安装"));
        return false;
    }

    const int answer = ::MessageBox(nullptr,
        _T("TrafficBar 读取 CPU/GPU 温度和功耗需要 PawnIO 内核驱动。\n\n")
        _T("检测到程序目录里已附带该驱动，现在自动安装吗？\n\n")
        _T("安装内容：\n")
        _T("  · 复制驱动到 C:\\Program Files\\PawnIO\n")
        _T("  · 注册为系统服务并启动\n")
        _T("  · 写入卸载信息（用于程序识别驱动已就绪）\n\n")
        _T("来源：开源项目 PawnIO（GPL-2.0，https://pawnio.eu）。安装后需重启本程序。"),
        _T("安装 PawnIO 驱动"),
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON1);
    if (answer != IDYES)
    {
        LogLine(_T("用户取消了 PawnIO 驱动安装"));
        return false;
    }

    // 1) 复制驱动到固定位置
    const CString targetDir = _T("C:\\Program Files\\PawnIO");
    ::CreateDirectory(targetDir, nullptr);
    const CString targetSys = targetDir + _T("\\PawnIO.sys");
    if (!::CopyFile(srcFile, targetSys, FALSE))
    {
        CString msg;
        msg.Format(_T("复制 PawnIO.sys 失败 err=%lu"), ::GetLastError());
        LogLine(msg);
        return false;
    }
    LogLine(_T("PawnIO.sys 已复制到 ") + targetSys);

    // 2) 注册并启动内核驱动服务
    SC_HANDLE scm = ::OpenSCManager(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (scm == nullptr)
    {
        CString msg;
        msg.Format(_T("打开服务管理器失败 err=%lu"), ::GetLastError());
        LogLine(msg);
        return false;
    }

    CString binPath;
    binPath.Format(_T("\\??\\%s"), static_cast<LPCTSTR>(targetSys));

    SC_HANDLE svc = ::CreateService(scm, _T("PawnIO"), _T("PawnIO Kernel Driver"),
        SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_AUTO_START,
        SERVICE_ERROR_NORMAL, binPath, nullptr, nullptr, nullptr, nullptr, nullptr);
    if (svc == nullptr && ::GetLastError() == ERROR_SERVICE_EXISTS)
        svc = ::OpenService(scm, _T("PawnIO"), SERVICE_ALL_ACCESS);

    bool started = false;
    if (svc != nullptr)
    {
        if (::StartService(svc, 0, nullptr))
        {
            started = true;
            LogLine(_T("PawnIO 服务已启动"));
        }
        else
        {
            const DWORD err = ::GetLastError();
            CString msg;
            // 1056 = 服务已在运行，视为成功
            if (err == ERROR_SERVICE_ALREADY_RUNNING)
            {
                started = true;
                msg = _T("PawnIO 服务已在运行");
            }
            else
            {
                msg.Format(_T("启动 PawnIO 服务失败 err=%lu"), err);
            }
            LogLine(msg);
        }
        ::CloseServiceHandle(svc);
    }
    else
    {
        CString msg;
        msg.Format(_T("注册 PawnIO 服务失败 err=%lu"), ::GetLastError());
        LogLine(msg);
    }
    ::CloseServiceHandle(scm);

    // 3) 写卸载项（LHM 靠 DisplayVersion 判断已安装）
    HKEY key = nullptr;
    if (::RegCreateKeyEx(HKEY_LOCAL_MACHINE,
        _T("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO"),
        0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS)
    {
        const wchar_t* version = L"2.0.1.0";
        ::RegSetValueEx(key, _T("DisplayVersion"), 0, REG_SZ,
            reinterpret_cast<const BYTE*>(version),
            static_cast<DWORD>((wcslen(version) + 1) * sizeof(wchar_t)));
        const wchar_t* publisher = L"namazso";
        ::RegSetValueEx(key, _T("Publisher"), 0, REG_SZ,
            reinterpret_cast<const BYTE*>(publisher),
            static_cast<DWORD>((wcslen(publisher) + 1) * sizeof(wchar_t)));
        ::RegCloseKey(key);
    }

    if (started)
    {
        LogLine(_T("PawnIO 驱动安装完成"));
        ::MessageBox(nullptr,
            _T("PawnIO 驱动安装完成。\n\n请重启 TrafficBar，温度和功耗就会正常显示。"),
            _T("TrafficBar"), MB_OK | MB_ICONINFORMATION);
    }
    return started;
}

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

    // 硬件树导出（诊断用，可选）
    m_getTree = reinterpret_cast<FnTree>(::GetProcAddress(m_dll, "TbGetHardwareTree"));

    m_inst->SetCpuEnable(true);
    m_inst->SetGpuEnable(true);
    m_available = true;

    if (!IsPawnIODriverPresent())
    {
        LogLine(_T("未检测到 PawnIO 驱动，尝试自动安装"));
        if (!TryInstallPawnIODriver())
        {
            m_lastError = _T("未检测到 PawnIO 驱动：温度/功耗会读取失败。")
                _T("可执行 winget install -e --id namazso.PawnIO 手动安装后重启");
            LogLine(m_lastError);
        }
    }
    else
    {
        LogLine(_T("CHardwareSampler 初始化成功（PawnIO 驱动已就绪）"));
    }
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

    // 读数 <= 0 视为无效：缺驱动时 LHM 会静默返回 0，
    // 显示成 "0°C / 0W" 会让人以为正常，统一按无效处理显示 "--"
    if (m_cpuTemp <= 0.0f) m_cpuTemp = -1.0f;
    if (m_cpuPower <= 0.0f) m_cpuPower = -1.0f;
    if (m_gpuTemp <= 0.0f) m_gpuTemp = -1.0f;
    if (m_gpuPower <= 0.0f) m_gpuPower = -1.0f;

    // 每 30 次采样（约 30 秒）记一行，方便用户反馈「某个平台读不到传感器」时定位：
    // 四项全是 -1 说明整轮采集失败；只有 GPU 项是 -1 说明只有显卡没识别到。
    // 第一次采样时把 LHM 枚举到的硬件树写进日志，用于诊断读不到数据的平台
    if (m_getTree != nullptr && !m_treeLogged)
    {
        m_treeLogged = true;
        const wchar_t* tree = m_getTree();
        if (tree != nullptr && *tree != L'\0')
        {
            LogLine(L"=== 硬件树开始（type: 2=CPU 4=NVIDIA 5=AMD 8=HDD 14=Intel显卡）===");
            LogLine(tree);
            LogLine(L"=== 硬件树结束 ===");
        }
        else
        {
            LogLine(L"硬件树为空：LHM 没有枚举到任何硬件");
        }
    }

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
