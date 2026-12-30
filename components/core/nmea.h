// Minimal NMEA 0183 reader: extracts UTC date and time from RMC and ZDA sentences, the position from RMC / GGA,
// and for the GPS status view the fix quality, satellites, HDOP, altitude, speed (GGA, GSA, GSV, RMC).
#pragma once
#include <cstdint>
#include <cstddef>

struct NmeaInfo {
    uint32_t good = 0;             // sentences with a good checksum so far (any type, with or without a fix)
    int64_t dataMono = 0;          // last sentence with a good checksum (any type)
    int64_t fixMono = 0;           // last sentence that reported a fix
    int fixQ = -1;                 // GGA: 0 none, 1 GPS, 2 DGPS, ...; -1 not seen
    int fixType = 0;               // GSA: 1 none, 2 2D, 3 3D; 0 not seen
    int satsUsed = -1;             // GGA
    int satsView = -1;             // GSV, all systems (GPS, GLONASS, Galileo, BeiDou, ...)
    float hdop = -1, alt = -9999, speedKn = -1;
    float courseDeg = -1;          // RMC: course over ground, degrees true (-1 = not given, e.g. standing still)
    int64_t motionMono = 0;        // last RMC with a fix: speedKn / courseDeg are from then
    char talkers[8] = {0};         // systems heard, e.g. "PLAB" (GP, GL, GA, GB/BD)
};

class NmeaTime {
public:
    // Feed received bytes; arrivalMonoMs is the monotonic time at which this chunk arrived.
    // Returns true when a valid time sentence was completed; then utcMs() is the time the
    // sentence states and sentenceStartMono() is when its first character arrived.
    bool feed(const uint8_t* data, size_t n, int64_t arrivalMonoMs);
    int64_t utcMs() const { return utc_; }
    int64_t sentenceStartMono() const { return start_; }
    static int64_t daysFromCivil(int y, int m, int d);     // days since 1970-01-01
    // GGA carries the time of day but no date (the IC-705 sends only GGA by default). With a hint
    // (the current clock, to within a few hours) GGA is accepted and given the nearest date.
    void setDateHint(int64_t utcMs) { hint_ = utcMs; }
    // Position from the last RMC or GGA sentence with a fix (degrees, north and east positive).
    bool hasPos() const { return posOk_; }
    double lat() const { return lat_; }
    double lon() const { return lon_; }
    const NmeaInfo& info() const { return info_; }
private:
    NmeaInfo info_;
    int view_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};      // satellites in view per system (GSV)
    void takeInfo(const char* const* f, int nf, const char* type, const char* talker);
    bool parse();
    char buf_[96];
    size_t len_ = 0;
    bool in_ = false;
    int64_t curStart_ = 0, start_ = 0, utc_ = 0, hint_ = 0;
    bool posOk_ = false;
    double lat_ = 0, lon_ = 0;
    void takePos(const char* la, const char* ns, const char* lo, const char* ew);
};
