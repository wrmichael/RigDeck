// Detailed APRS map on the microSD card: loading at start-up and the web page's upload (see mapfile.cpp).
#pragma once
#include "app.h"
#include "esp_http_server.h"
void mapfile_start(App& app, bool haveCard);
void mapfile_register(httpd_handle_t srv);
#include <functional>
#include <string>
// HTTPS GET (certificate bundle); each piece of the body goes to sink (false = stop). Returns "" or why it failed.
std::string web_get(const std::string& url, const std::function<bool(const char*, int, int64_t)>& sink, int timeoutMs = 15000);
// QRZ.com name lookups for the logger (qrz.cpp): App::qrzLookup / qrzAnswer.
void qrz_start(App& app);
// For background fetches (update check, K0DOG): waits until a transmission has just ended, or until nothing has been
// sent for 20 s (at most 3 minutes), so the HTTPS connection's memory is not taken while the radio is transmitting.
void web_wait_rx(App& app);
// Every 6 hours on a home network: which releases the RigDeck site has (App::setReleases, "update available").
void updcheck_start(App& app);
// K0DOG game: downloaded to the microSD card and served from there (k0dog.cpp).
void k0dog_start(App& app);
void k0dog_register(httpd_handle_t srv);
// DX hours: cty.dat on the microSD card (downloaded from country-files.com) and App::dxWork (ctydat.cpp).
void ctydat_start(App& app);
// Emailing the log (mailer.cpp): POST /api/mail a=send&f=cur|all, a=stat.
void mailer_register(httpd_handle_t srv, App& app);
void mailer_start(const std::string& f);              // cur / all / aprsin / aprsout / aprs (see mailer.cpp)
std::string mailer_status(bool* busy);
// Shared worked-before list (worklist.cpp): GET/POST /api/wl, and the copy's sync task.
void worklist_register(httpd_handle_t srv, App& app);
#include "spacewx.h"
