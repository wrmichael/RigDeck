// POTA parks near here: the park list on the microSD card and the closest parks (parks_srv.cpp).
#pragma once
#include <string>
#include <vector>
#include "app.h"
#include "esp_http_server.h"
#include "parks.h"

void parks_start(App& app);
void parks_register(httpd_handle_t srv);
ParksView parks_view();
void parks_download();                   // over a home network, from pota.app
void parks_refresh();                    // read the file again for our position
std::string parks_use(const std::string& ref);   // Reference (MY_SIG_INFO) = ref, Programme (MY_SIG) = POTA
