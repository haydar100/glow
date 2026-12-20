#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QTime>
#include <QTimeZone>

// Glow's circadian rhythm: a white that follows the sun through the day, warm
// and dim at night, cool and bright around noon. The bulbs can't keep a
// schedule of their own over the local protocol (the WiZ app stores its
// rhythm through WiZ's cloud), so Glow sends the steps itself.
namespace circadian {

struct Location {
    bool valid = false;
    double latitude = 0;
    double longitude = 0;
};

struct Sun {
    QTime sunrise{7, 0};
    QTime sunset{19, 0};
};

// The warmest white, at night, and the coolest, around noon; the rest of the
// day falls between them.
struct Range {
    int night = 2200;
    int day = 5500;
};

struct Step {
    int kelvin = 2200;
    int brightness = 40;
};

// Where the time zone's main city is, from tzdb's table of zones and their
// aliases (share/zones.tab), or an invalid location for a zone it lacks.
Location locationOfZone(const QByteArray &zone, const QByteArray &table);
// The system time zone's location, from the table compiled into Glow.
Location systemLocation();

// Sunrise and sunset in local time on that date (NOAA's approximation, good
// to a minute or two). Without a location, or in a polar day or night, 7:00
// and 19:00.
Sun sunOn(const QDate &date, const Location &where, const QTimeZone &zone);

// The white and brightness for a moment, given that day's sun.
Step stepAt(const QTime &time, const Sun &sun, const Range &range = {});

} // namespace circadian
