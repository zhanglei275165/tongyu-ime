#include "status_actions.h"
#include "ime_state.h"

// 状态栏按钮里"只改全局状态"的部分。
// 抽到独立模块是为了能脱离 text_service 单独单测（text_service 里那个 lambda
// 依赖 COM 上下文，测试程序里没有）。
// 返回 true = 该按钮只改状态；false = 需要外部弹窗（设置/表情/多功能）
bool StatusBarToggleState(int idx) {
    switch (idx) {
    case SB_CNEN:
        ImeState::SetChineseMode(!ImeState::ChineseMode());
        return true;
    default:
        return false;   // 设置/表情/工具 需要外部弹窗
    }
}

// 组装多功能（工具）菜单项
// v33：工具菜单只保留 手写输入 + 查字典（字彙）；夜间模式/中文标点/U·V模式说明/
// 设置/关于 全部归入设置窗口（老板要求：工具只留手写和词典，其他都归设置）
std::vector<Popup::MenuItem> BuildMoreMenuItems() {
    std::vector<Popup::MenuItem> items;
    items.push_back({ L"手写输入", CMD_HANDWRITE, false, false });
    items.push_back({ L"查字典（字彙）", CMD_DICT, false, false });
    return items;
}
