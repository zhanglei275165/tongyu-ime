#include "stroke_recognizer.h"
#include <cmath>
#include <algorithm>

static const double PI = 3.141592653589793;

void StrokeRecognizer::BeginStroke(POINT pt) {
    EndStroke();  // 若上一笔未提交先提交
    _current.clear();
    _current.push_back(pt);
}

// 夹角（0~180），忽略方向
static double TurnAngle(POINT a, POINT b, POINT c) {
    double v1x = b.x - a.x, v1y = b.y - a.y;
    double v2x = c.x - b.x, v2y = c.y - b.y;
    double n1 = sqrt(v1x*v1x + v1y*v1y), n2 = sqrt(v2x*v2x + v2y*v2y);
    if (n1 < 1 || n2 < 1) return 0;
    double cosv = (v1x*v2x + v1y*v2y) / (n1*n2);
    if (cosv > 1) cosv = 1; if (cosv < -1) cosv = -1;
    return acos(cosv) * 180.0 / PI;
}

char StrokeRecognizer::Classify(POINT a, POINT b) {
    int dx = b.x - a.x, dy = b.y - a.y;
    double ang = atan2((double)dy, (double)dx) * 180.0 / PI;  // 屏幕 y 向下
    if (ang < 0) ang += 360;
    // 五笔画编码（屏幕坐标 y 向下）：
    //   h 横：→(0°) 或 ←(180°)
    //   s 竖：↓(90°) 或 ↑(270°)
    //   p 撇：↙(135°) 从右上到左下
    //   n 捺：↘(45°)  从左上到右下
    //   z 折：由 RecognizeStroke 的方向突变检测处理
    if (ang < 22 || ang >= 338) return 'h';      // →
    if (ang >= 158 && ang < 202) return 'h';     // ←
    if (ang >= 68 && ang < 112)  return 's';     // ↓
    if (ang >= 248 && ang < 292) return 's';     // ↑
    if (ang >= 22 && ang < 68)   return 'n';     // ↘ 捺
    if (ang >= 112 && ang < 158) return 'p';     // ↙ 撇
    //  ↗(22~-22 之间靠上) 与 ↖ 归到最接近的横/撇：
    if (ang >= 292 && ang < 338) return 'h';     // ↗ 提，归横
    return 'p';                                  // ↖ 归撇
}

char StrokeRecognizer::RecognizeStroke(const std::vector<POINT>& pts) {
    size_t n = pts.size();
    if (n < 2) return 0;

    // 1) 折笔检测：沿轨迹采样，任一段出现明显转折(>=50°)即判为折 z。
    //    为保证稳定，采样间隔取 6 个点，避免鼠标抖动误判。
    if (n >= 6) {
        double maxTurn = 0;
        // 多尺度采样：step=3 与 step=6 都检查，短折/长折都能抓到。
        // 密集点(每3px)下 step=3 覆盖约9px 的局部转折，足以识别竖提这类短折。
        const size_t steps[] = { 3, 6 };
        for (size_t si = 0; si < 2; ++si) {
            size_t step = steps[si];
            for (size_t i = step; i + step < n; ++i) {
                double t = TurnAngle(pts[i-step], pts[i], pts[i+step]);
                if (t > maxTurn) maxTurn = t;
            }
        }
        // 横折/竖折/竖提/横钩等转折普遍 70~110°，手写的钝折可能只有 40°；
        // 40° 阈值可覆盖真实手写，同时高于正常运笔抖动(<20°)。
        if (maxTurn >= 40) return 'z';
    }

    // 2) 无折：首尾方向分类
    return Classify(pts.front(), pts.back());
}

bool StrokeRecognizer::AddPoint(POINT pt) {
    if (_current.empty()) { _current.push_back(pt); return false; }
    POINT last = _current.back();
    if (abs(pt.x - last.x) < 2 && abs(pt.y - last.y) < 2) return false;
    _current.push_back(pt);
    return true;
}

void StrokeRecognizer::EndStroke() {
    if (_current.size() < 2) { _current.clear(); return; }
    char c = RecognizeStroke(_current);
    if (c) _code.push_back(c);
    _strokes.push_back(_current);
    _current.clear();
}

void StrokeRecognizer::Clear() {
    _current.clear();
    _strokes.clear();
    _code.clear();
}

std::string StrokeRecognizer::Code() const {
    return _code;
}
