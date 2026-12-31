// Sends finished QSOs to a logging program over the network.
#pragma once
#include <string>
#include <vector>
#include <cstdint>
bool netSendUdp(const std::string& host, int port, const uint8_t* data, size_t len);
bool netReachable(const std::string& host, int port, int timeoutMs = 3000);   // internet check (dead man's switch)
// Set by the board: is this host on a network the board is on (its home network's subnet, or its own hotspot's),
// or out on the internet while the home network is joined? UDP has no answer, so a packet to a LAN address the
// board cannot reach (out on a phone's hotspot) would still count as sent. Not set (host tests): always true.
extern bool (*netCanReach)(const std::string& host);
bool netSendTcp(const std::string& host, int port, const uint8_t* data, size_t len, int timeoutMs = 3000);
