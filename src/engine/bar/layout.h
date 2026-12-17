// Where everything on the bar goes. Pure arithmetic in 1/96 inch, the same for all four edges.
#pragma once
#include "core/win.h"
namespace wc::bar {
struct Box { float x = 0, y = 0, w = 0, h = 0; bool empty() const { return w <= 0 || h <= 0; } };
struct Wants { float width = 0, height = 0; bool vertical = false, centered = false; std::vector<float> buttons, widgets; int tasks = 0; float taskMin = 44, taskMax = 44, more = 24, pad = 6, gap = 3; };
struct Places { std::vector<Box> buttons, tasks, widgets; Box more; int hidden = 0; };   // widgets that do not fit are empty; hidden: tasks behind the "more" button
Places arrange(const Wants& w);
enum class Edge { Left, Top, Right, Bottom };    // the numbers Windows uses
Edge edgeOf(const std::wstring& name);
RECT stripAt(const RECT& monitor, Edge e, int thickness);
}
