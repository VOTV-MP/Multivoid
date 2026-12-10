#pragma once

namespace ui::host_session_choices {

struct Answer {
    const wchar_t* title;
    const wchar_t* detail;
};

struct Selector {
    void* bg[2]    = {nullptr, nullptr};
    void* edge[2]  = {nullptr, nullptr};
    void* face[2]  = {nullptr, nullptr};
    void* title[2] = {nullptr, nullptr};
    int   chosen   = 0;
    int   hover    = -1;
    bool  editable = true;
};

bool Build(void* column, const wchar_t* heading, const Answer (&answers)[2], Selector& out);
void Repaint(const Selector& s);
int HoverAt(const Selector& s, long hx, long hy);
bool HandleClick(Selector& s, long hx, long hy, int& outChosen);
void ClearWidgets(Selector& s);

}  // namespace ui::host_session_choices