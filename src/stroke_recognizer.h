#pragma once
#include <vector>
#include <string>
#include <windows.h>

// 手写笔迹 -> 五笔画序列识别器
// 把鼠标轨迹按方向切成 横(h) 竖(s) 撇(p) 捺(n) 折(z)
class StrokeRecognizer {
public:
    // 开始一个笔画
    void BeginStroke(POINT pt);
    // 轨迹点，返回是否产生了新笔画
    bool AddPoint(POINT pt);
    // 结束当前笔画
    void EndStroke();
    // 清空
    void Clear();
    // 当前笔画序列，如 "hspnz"
    std::string Code() const;
    // 笔画数
    int StrokeCount() const { return (int)_strokes.size(); }
    // 获取当前正在画的笔画轨迹（供绘制）
    const std::vector<POINT>& CurrentStroke() const { return _current; }
    // 所有已完成笔画（供绘制）
    const std::vector<std::vector<POINT>>& Strokes() const { return _strokes; }
private:
    std::vector<std::vector<POINT>> _strokes;  // 已完成笔画
    std::vector<POINT> _current;               // 当前笔画
    std::string _code;                         // 已识别笔画码
    static char Classify(POINT a, POINT b);    // 两点方向 -> 笔画类型
    // 单笔识别：先判是否折(z)，否则按首尾方向分类
    static char RecognizeStroke(const std::vector<POINT>& pts);
};
