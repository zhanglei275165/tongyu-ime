#pragma once
#include <windows.h>
#include <vector>
#include "popup_menu.h"

// 状态栏按钮索引（与 status_bar.cpp 内部枚举保持一致）
// v36：删除全角/半角（老板确认无用，日常中文输入只用半角）
// v49：删除标点按钮（老板确认无用，中英标点切换只在设置窗口里）
enum {
    SB_CNEN = 0,      // 中英切换
    SB_SETTINGS,      // 设置
    SB_EMOJI,         // 表情面板
    SB_MORE,          // 工具
};

// 多功能菜单命令 ID
enum {
    CMD_HANDWRITE = 1, CMD_DICT, CMD_UMODE, CMD_VMODE,
    CMD_NIGHT_TOGGLE, CMD_PUNCT_TOGGLE,
    CMD_SETTINGS, CMD_ABOUT
};

// 状态栏按钮里"只改全局状态"的部分。
// 抽到独立模块是为了能脱离 text_service 单独单测（text_service 里那个 lambda
// 依赖 COM 上下文，测试程序里没有）。
// 返回 true = 该按钮只改状态；false = 需要外部弹窗（设置/表情/多功能）
bool StatusBarToggleState(int idx);

// 组装多功能菜单项
std::vector<Popup::MenuItem> BuildMoreMenuItems();
