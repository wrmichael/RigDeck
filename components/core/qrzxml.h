// QRZ.com XML data service: the few pieces RigDeck reads from its answers (session key, first name, errors).
// Host-testable (t_qrz). The request itself is made by main/qrz.cpp.
#pragma once
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>

namespace qrzxml {

// The text of the first <tag>...</tag> in x, with the XML escapes turned back ("" when there is none).
inline std::string tag(std::string_view x, std::string_view t) {
    std::string open = "<" + std::string(t) + ">", close = "</" + std::string(t) + ">";
    size_t a = x.find(open);
    if (a == std::string_view::npos) return "";
    a += open.size();
    size_t b = x.find(close, a);
    if (b == std::string_view::npos) return "";
    std::string_view v = x.substr(a, b - a);
    std::string o;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] != '&') { o += v[i]; continue; }
        static const struct { const char* e; char c; } k[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
        bool done = false;
        for (auto& e : k) {
            size_t n = strlen(e.e);
            if (v.compare(i, n, e.e) == 0) { o += e.c; i += n - 1; done = true; break; }
        }
        if (!done) o += '&';
    }
    // trim
    size_t s = o.find_first_not_of(" \t\r\n"), e = o.find_last_not_of(" \t\r\n");
    return s == std::string::npos ? "" : o.substr(s, e - s + 1);
}

// QRZ.com's first-name field often ends in the middle initial ("David B", "Wayne R."): leave that out, so
// "TU {NAME}" reads "TU David". Two-word first names ("Mary Ann") stay whole.
inline std::string firstName(std::string n) {
    while (true) {
        size_t sp = n.find_last_of(' ');
        if (sp == std::string::npos || sp == 0) return n;
        std::string last = n.substr(sp + 1);
        if (!last.empty() && last.back() == '.') last.pop_back();
        if (last.size() != 1 || !isalpha((unsigned char)last[0])) return n;
        n.erase(n.find_last_not_of(' ', sp) + 1);
    }
}

// What an answer says. key: the session key (login answers); name: the first name (lookups); error: QRZ's message.
struct Answer {
    std::string key, name, error;
    bool notFound = false;      // the call is not in QRZ's data
    bool needLogin = false;     // no key, or the key has run out: log in again
};
inline Answer read(std::string_view x) {
    Answer a;
    a.key = tag(x, "Key");
    a.error = tag(x, "Error");
    size_t c = x.find("<Callsign>");
    if (c != std::string_view::npos) a.name = firstName(tag(x.substr(c), "fname"));   // first name
    std::string e;
    for (char ch : a.error) e += (char)tolower((unsigned char)ch);
    a.notFound = e.find("not found") != std::string::npos;
    a.needLogin = !a.notFound && a.key.empty() && (e.find("session") != std::string::npos || e.find("key") != std::string::npos);
    return a;
}

}  // namespace qrzxml
