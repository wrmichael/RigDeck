#pragma once
// One log line on the TCP connections that hold data (to trace internal DMA-capable RAM). The snapshot is
// taken in lwIP's own thread without waiting; netdiag_poll() (control task, every round) logs it. why: a few
// words for the line ("RAM low point", "every 5 min"). A call while the previous one is not logged is dropped.
void netdiag_tcp_log(const char* why);
void netdiag_poll();
