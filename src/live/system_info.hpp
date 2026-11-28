#pragma once

#include <string>
#include <windows.h>

namespace gfg {

double displayRefreshHz(HWND window);
std::string windowTitle(HWND w);
int queryHags(LUID luid);
bool monitorIsHdr(HMONITOR mon);
bool displayAdapter(HMONITOR mon, std::string& name, LUID& luid);

}  // namespace gfg
