// Secure login (auth.cpp): with Settings loginOn and a password set, page requests need a login token.
#pragma once
#include "esp_http_server.h"
class App;

void auth_init(App& app);
void auth_register(httpd_handle_t srv);   // POST /api/auth
bool auth_required();                     // login on and a password set
bool auth_ok(httpd_req_t* req);           // the request carries a valid token (or no login is needed)
bool auth_token_ok(const char* hex);      // the same for a token taken from elsewhere (the audio stream)
bool auth_https_worker_start();           // the secure page's request task (https_srv.cpp)
void auth_https_worker_stop();
