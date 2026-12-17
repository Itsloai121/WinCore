#include "layout.h"
#include <algorithm>
#include <cmath>
namespace wc::bar {
Places arrange(const Wants& w) {
    Places p; float length = w.vertical ? w.height : w.width, across = w.vertical ? w.width : w.height;
    auto box = [&](float at, float size) { float in = std::min(3.f, across * .08f); return w.vertical ? Box{in, at, across - 2 * in, size} : Box{at, in, size, across - 2 * in}; };
    float buttons = 0; for (float b : w.buttons) buttons += b + w.gap;
    float least = w.pad * 2 + buttons + (w.tasks ? w.more : 0); size_t first = 0; float widgets = 0; for (float x : w.widgets) widgets += x + w.gap;
    while (first < w.widgets.size() && least + widgets > length) widgets -= w.widgets[first++] + w.gap;   // the clock is last, so it stays longest
    p.widgets.resize(w.widgets.size()); float at = length - w.pad - widgets; for (size_t i = first; i < w.widgets.size(); ++i) { p.widgets[i] = box(at + w.gap, w.widgets[i]); at += w.widgets[i] + w.gap; }
    float room = length - w.pad * 2 - buttons - widgets; int shown = w.tasks; float size = 0;
    if (w.tasks) {
        size = std::min(w.taskMax, std::floor(room / (float)w.tasks - w.gap));
        if (size < w.taskMin) { shown = std::clamp((int)std::floor((room - w.more - w.gap) / (w.taskMin + w.gap)), 0, w.tasks); size = w.taskMin; }
    }
    p.hidden = w.tasks - shown; float used = buttons + (float)shown * (size + w.gap) + (p.hidden ? w.more + w.gap : 0), x = w.pad;
    if (w.centered) x = std::clamp((length - used) / 2, w.pad, std::max(w.pad, length - w.pad - widgets - used));
    for (float b : w.buttons) { p.buttons.push_back(box(x, b)); x += b + w.gap; } for (int i = 0; i < shown; ++i) { p.tasks.push_back(box(x, size)); x += size + w.gap; } if (p.hidden) p.more = box(x, w.more);
    return p;
}
Edge edgeOf(const std::wstring& n) { return n == L"left" ? Edge::Left : n == L"right" ? Edge::Right : n == L"bottom" ? Edge::Bottom : Edge::Top; }
RECT stripAt(const RECT& m, Edge e, int t) {
    RECT r = m; switch (e) { case Edge::Left: r.right = r.left + t; break; case Edge::Top: r.bottom = r.top + t; break; case Edge::Right: r.left = r.right - t; break; case Edge::Bottom: r.top = r.bottom - t; break; } return r;
}
}
