// ============================================================================
//  TrafficBar - Windows 11 任务栏硬件监控条
//  TrafficBar.h —— 应用对象声明（CWinApp 派生）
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

#include "resource.h"

class CTrafficBarApp : public CWinApp
{
public:
    virtual BOOL InitInstance() override;
};

extern CTrafficBarApp theApp;
