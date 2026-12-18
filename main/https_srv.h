// HTTPS server on port 443 (https_srv.cpp): the same requests as port 80, for the browser features that need a
// secure page (microphone, share menu).
#pragma once
#include "esp_http_server.h"

// Starts the server (making this board's certificate the first time) and calls registerAll for its handlers.
void https_start(void (*registerAll)(httpd_handle_t));
