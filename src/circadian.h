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

// Hours of the user's own, instead of the sun's: when the morning warm-up
// begins, and when the lights reach their night white. Night may start after
// midnight.
struct Hours {
    QTime dayStart{7, 0};
    QTime nightStart{23, 0};
};

// When the rhythm's day happens: by the sun, or by the user's hours, with
// other hours on Saturday and Sunday if they like.
struct Schedule {
    bool ownHours = false;
    Hours week;
    bool weekendHours = false;
    Hours weekend{{9, 0}, {0, 30}};

    const Hours &hoursOn(const QDate &date) const {
        return weekendHours && date.dayOfWeek() >= 6 ? weekend : week;
    }
};

struct Step {
    int kelvin = 2200;
    int brightness = 40;
    bool operator==(const Step &other) const { return kelvin == other.kelvin && brightness == other.brightness; }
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
// The same by the user's hours that day; the moment is in minutes after that
// day's midnight, and may run past the next one.
Step stepAt(double minute, const Hours &hours, const Range &range = {});
// The white and brightness at a moment, by the schedule. A night past
// midnight still belongs to the evening before it.
Step stepOn(const QDateTime &when, const Schedule &schedule, const Sun &sun, const Range &range = {});

// The shortest and longest day the user's hours allow, in minutes, so the
// day keeps room for its morning and evening.
constexpr int ShortestDay = 8 * 60;
constexpr int LongestDay = 20 * 60;

} // namespace circadian
