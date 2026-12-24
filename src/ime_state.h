#pragma once
// 全局输入状态（进程级）
//
// 为什么需要：状态栏是独立窗口，而中英模式原先是 TextService 的线程私有成员。
// 两者不同步 -> 状态栏切了中英，主服务不知道。这里把可由 UI 改写的状态提到进程级，
// 主服务每次按键实时读取，状态栏改完立即生效。

#include <string>

namespace ImeState {

// ---- 中英模式 ----
bool ChineseMode();          // true=中文组字, false=英文直出
void SetChineseMode(bool b); // 切换并持久化

// ---- 英文锁定（已从状态栏移除，仅在多功能菜单切换）----
// 锁定后无论是否中文模式，字母一律直通英文（类似 QQ 的"锁定英文"）

// ---- 中英标点（状态栏第 3 个图标）----
// false 时标点走半角
bool ChinesePunct();
void SetChinesePunct(bool b);

// ---- 夜间模式（已从状态栏移除，仅在多功能菜单切换）----
bool NightMode();
void SetNightMode(bool b);

// ---- 统一入口：把所有可持久化状态读一遍（启动/设置变更后调用）----
void Load();
void Save();

// 设置文件路径（%APPDATA%\TongyuIME\ime_state.ini）
std::wstring StateFilePath();

} // namespace ImeState
