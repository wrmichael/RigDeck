// The radio's receive audio for web pages: http://<RigDeck>:8002/audio (see rxstream.cpp).
#pragma once
#include <cstdint>

void rxstream_start();                                   // the server task (TCP port 8002)
void rxstream_push48k(const int16_t* x, int n);          // receive audio, 48 kHz mono; cheap when nobody listens
