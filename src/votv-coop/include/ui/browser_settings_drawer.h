
#pragma once

namespace ui::native_screen {
struct WindowShell;
}

namespace ui::browser_settings_drawer {

bool Build(const ui::native_screen::WindowShell& shell, void* backDonor);
void Forget();
void OnBrowserShown();

bool IsOpen();
void Close();

void Tick();
bool OnReleaseEdge();

}  // namespace ui::browser_settings_drawer