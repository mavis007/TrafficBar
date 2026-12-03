// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  TrafficBar.cpp —— 应用入口：单实例、依赖目录、主窗口启动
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
#include "TrafficBar.h"
#include "TaskBarDlg.h"

CTrafficBarApp theApp;

/// 往 exe 同目录的 debug.log 追加一行 UTF-8 日志。
///
/// 用 UTF-8 而不是 CStdioFile 的文本模式：后者在中文系统上按 GBK 转码，
/// 中文内容会变成乱码或整行丢失，排查问题时反而看不到关键信息。
/// 这个函数是唯一的诊断出口，出错时（例如目录只读）静默吞掉，不影响主流程。
void LogLine(LPCTSTR msg)
{
    try
    {
        // 日志写在 exe 同目录，程序挪到哪都跟着走
        static CString logPath;
        if (logPath.IsEmpty())
        {
            TCHAR exePath[MAX_PATH]{};
            ::GetModuleFileName(nullptr, exePath, MAX_PATH);
            logPath = exePath;
            const int slash = logPath.ReverseFind(_T('\\'));
            if (slash > 0)
                logPath = logPath.Left(slash + 1);
            logPath += _T("debug.log");
        }

        CFile f;
        if (f.Open(logPath, CFile::modeCreate | CFile::modeNoTruncate | CFile::modeWrite))
        {
            f.SeekToEnd();
            CString line = CTime::GetCurrentTime().Format(_T("%H:%M:%S ")) + msg + _T("\r\n");

            const int need = ::WideCharToMultiByte(CP_UTF8, 0, line, -1, nullptr, 0, nullptr, nullptr);
            if (need > 1)
            {
                char* buf = new char[need];
                ::WideCharToMultiByte(CP_UTF8, 0, line, -1, buf, need, nullptr, nullptr);
                f.Write(buf, need - 1);
                delete[] buf;
            }
            f.Close();
        }
    }
    catch (...) {}
}

/// 应用入口。
///
/// 顺序上有几处不能调换：
///   1. SetDllDirectory 必须赶在第一次 LoadLibrary 之前（硬件模块在对话框
///      初始化时才加载，所以放在最前面是安全的）；
///   2. 单实例互斥量要在建窗口之前判断，否则第二个实例会闪一下窗口再退出；
///   3. 主窗口必须 new 出来。如果用局部变量，InitInstance 返回后对象析构，
///      而消息循环还在跑，进程会立刻退出（这个坑踩过）。
BOOL CTrafficBarApp::InitInstance()
{
    LogLine(_T("InitInstance start"));

    // 依赖 DLL 统一放在 exe 旁边的 bin 子目录：先把它加进 native 搜索路径，
    // 托管程序集的查找靠同目录的 TrafficBar.exe.config 里的 probing privatePath。
    {
        TCHAR exePath[MAX_PATH]{};
        ::GetModuleFileName(nullptr, exePath, MAX_PATH);
        CString dir(exePath);
        const int slash = dir.ReverseFind(_T('\\'));
        if (slash > 0)
            dir = dir.Left(slash);
        const CString binDir = dir + _T("\\bin");
        if (::GetFileAttributes(binDir) != INVALID_FILE_ATTRIBUTES)
            ::SetDllDirectory(binDir);
    }

    CWinApp::InitInstance();
    SetRegistryKey(_T("TrafficBar"));

    HANDLE hMutex = CreateMutex(nullptr, FALSE, _T("TrafficBar_SingleInstance"));
    if (hMutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        LogLine(_T("already running"));
        CloseHandle(hMutex);
        return FALSE;
    }

    // 必须堆分配：局部变量在 InitInstance 返回后析构，
    // 消息循环会跑在悬空指针上导致进程直接退出
    CTaskBarDlg* pDlg = new CTaskBarDlg();
    m_pMainWnd = pDlg;
    BOOL created = pDlg->Create();
    LogLine(created ? _T("Create ok") : _T("Create failed"));

    if (!created)
    {
        delete pDlg;
        m_pMainWnd = nullptr;
        AfxMessageBox(_T("TrafficBar 窗口创建失败"));
        return FALSE;
    }

    LogLine(_T("message loop"));
    return TRUE;
}
