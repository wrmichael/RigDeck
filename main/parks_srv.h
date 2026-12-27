// Parks near here (POTA, WWFF): the park lists on the microSD card and the closest parks (parks_srv.cpp).
#pragma once
#include <string>
#include <vector>
#include "app.h"
#include "esp_http_server.h"
#include "parks.h"

void parks_start(App& app);
void parks_register(httpd_handle_t srv);
ParksView parks_view();
void parks_download();                   // over a home network: the list in use (WWFF's while CQ WWFF, else POTA's)
void parks_download_prog(int prog);      // parks::POTA (pota.app) or parks::WWFF (wwff.co)
void parks_refresh();                    // read the file again for our position
std::string parks_use(const std::string& ref);   // Reference (MY_SIG_INFO) = ref, Programme (MY_SIG) = POTA
