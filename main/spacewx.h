// Propagation screen: NOAA SWPC solar flux and K index (spacewx.cpp). spacewx_refresh starts the fetching (first
// call) or asks for a fetch now; spacewx_get returns the last result.
#pragma once
#include <cstdint>
#include <string>
class App;
struct SpaceWx { bool ok = false, busy = false; int sfi = 0; float kp = 0; int64_t gotUtc = 0; std::string err; };
void spacewx_refresh(App& app);
SpaceWx spacewx_get();
