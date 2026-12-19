// HTTPS server on port 443 (https_srv.cpp), started only while needed: for Share (email from a phone) and while
// Talk is on. The same requests as port 80.
#pragma once
#include <string>
#include "esp_http_server.h"

void https_init(void (*registerAll)(httpd_handle_t));   // the handlers to register each time it starts
bool https_start(const char* why, std::string* err = nullptr);   // err: why not, for the page
bool https_running();                      // start now (making a certificate when needed)
void https_stop_soon();                                  // the secure page is done (stops on the next poll)
void https_seen(httpd_handle_t h);                       // a state request: a secure page is open, if h is ours
bool https_is(httpd_handle_t h);                         // h is the HTTPS server
void https_poll(bool keepOn);                            // control task, each round: keepOn = Talk is on
