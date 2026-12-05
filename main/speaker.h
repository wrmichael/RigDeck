// The board's own speaker (Waveshare 7B: ES8311 codec, NS4150B amplifier, speaker connector): the radio's receive
// audio when switched on (muted while transmitting) and the CW trainer's tone. Boards without a display build
// (NANO) have no speaker code: every call below does nothing there.
#pragma once
#include <cstdint>
#include <vector>

void spk_start();                                        // codec, amplifier and the speaker task (7B)
bool spk_present();                                      // the codec answered
void spk_config(bool radioOn, int volume, bool tx);      // from the screen's refresh: switch, 0-100, transmitting
void spk_radio48k(const int16_t* mono, int n);           // receive audio, 48 kHz mono (from the USB audio task)
void spk_morse(const std::vector<int>& segs, int hz, int volume);   // trainer: key-down (> 0) / key-up (< 0) ms
void spk_morse_stop();
bool spk_morse_busy();
void spk_key(bool down, int hz, int volume);             // a live key (sending practice)
