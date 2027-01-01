#pragma once

#include <windows.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace coverage {

inline RECT ClampRect(const RECT& r, const RECT& bounds) {
    return RECT{(std::max)(r.left, bounds.left), (std::max)(r.top, bounds.top),
                (std::min)(r.right, bounds.right), (std::min)(r.bottom, bounds.bottom)};
}

// 判断 target 的并集覆盖：先把 target 向内收缩 tolerance 像素，再逐条 x 区间检查矩形并集是否盖满。
inline bool RectsCover(const RECT& target, const std::vector<RECT>& rects, LONG tolerance = 2) {
    const RECT inner{target.left + tolerance, target.top + tolerance, target.right - tolerance,
                     target.bottom - tolerance};
    if (inner.right <= inner.left || inner.bottom <= inner.top) return false;

    std::vector<RECT> clipped;
    std::vector<LONG> xs;
    xs.reserve(rects.size() * 2 + 2);
    xs.push_back(inner.left);
    xs.push_back(inner.right);
    for (const RECT& r : rects) {
        const RECT c = ClampRect(r, inner);
        if (c.right <= c.left || c.bottom <= c.top) continue;
        clipped.push_back(c);
        xs.push_back(c.left);
        xs.push_back(c.right);
    }
    if (clipped.empty()) return false;

    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    std::vector<std::pair<LONG, LONG>> spans;
    for (size_t i = 0; i + 1 < xs.size(); ++i) {
        const LONG x0 = xs[i];
        const LONG x1 = xs[i + 1];
        if (x1 <= x0) continue;
        spans.clear();
        for (const RECT& c : clipped) {
            if (c.left <= x0 && c.right >= x1) spans.emplace_back(c.top, c.bottom);
        }
        if (spans.empty()) return false;
        std::sort(spans.begin(), spans.end());
        LONG y = inner.top;
        for (const auto& span : spans) {
            if (span.first > y) break;
            if (span.second > y) y = span.second;
            if (y >= inner.bottom) break;
        }
        if (y < inner.bottom) return false;
    }
    return true;
}

}  // namespace coverage
