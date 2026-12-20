#include "circadian.h"

#include <QFile>
#include <QList>
#include <QTimeZone>
#include <QtMath>

namespace circadian {

namespace {

// "+5050" or "+505012" as degrees, given how many digits the degrees take.
double parseCoordinate(const QByteArray &text, int degreeDigits) {
    if (text.size() < 1 + degreeDigits + 2)
        return qQNaN();
    const double sign = text.at(0) == '-' ? -1 : 1;
    const double degrees = text.mid(1, degreeDigits).toDouble();
    const double minutes = text.mid(1 + degreeDigits, 2).toDouble();
    const double seconds = text.size() >= 1 + degreeDigits + 4 ? text.mid(3 + degreeDigits, 2).toDouble() : 0;
    return sign * (degrees + minutes / 60 + seconds / 3600);
}

int minutesOf(const QTime &time) {
    return time.hour() * 60 + time.minute();
}

} // namespace

Location locationOfZone(const QByteArray &zone, const QByteArray &table) {
    QByteArray name = zone;
    // An alias points at a zone with coordinates; follow at most a few.
    for (int hop = 0; hop < 4; ++hop) {
        QByteArray target;
        for (const QByteArray &line : table.split('\n')) {
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            const QList<QByteArray> fields = line.split('\t');
            if (fields.size() < 2 || fields.at(1).trimmed() != name)
                continue;
            const QByteArray first = fields.at(0);
            if (first.startsWith('@')) {
                target = first.mid(1);
                continue;
            }
            // +DDMM+DDDMM or +DDMMSS+DDDMMSS: the longitude starts at the
            // second sign.
            const int split = std::max(first.indexOf('+', 1), first.indexOf('-', 1));
            if (split < 0)
                continue;
            Location where;
            where.latitude = parseCoordinate(first.left(split), 2);
            where.longitude = parseCoordinate(first.mid(split), 3);
            where.valid = !qIsNaN(where.latitude) && !qIsNaN(where.longitude);
            if (where.valid)
                return where;
        }
        if (target.isEmpty())
            break;
        name = target;
    }
    return {};
}

Location systemLocation() {
    QFile file(":/zones.tab");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return locationOfZone(QTimeZone::systemTimeZoneId(), file.readAll());
}

Sun sunOn(const QDate &date, const Location &where, const QTimeZone &zone) {
    Sun sun;
    if (!where.valid || !date.isValid())
        return sun;
    const double gamma = 2 * M_PI / 365 * (date.dayOfYear() - 1);
    const double equation = 229.18 * (0.000075 + 0.001868 * qCos(gamma) - 0.032077 * qSin(gamma)
                                      - 0.014615 * qCos(2 * gamma) - 0.040849 * qSin(2 * gamma));
    const double declination = 0.006918 - 0.399912 * qCos(gamma) + 0.070257 * qSin(gamma)
                               - 0.006758 * qCos(2 * gamma) + 0.000907 * qSin(2 * gamma)
                               - 0.002697 * qCos(3 * gamma) + 0.00148 * qSin(3 * gamma);
    const double latitude = qDegreesToRadians(where.latitude);
    // The sun's center 0.833° below the horizon, for refraction and its size.
    const double cosine = qCos(qDegreesToRadians(90.833)) / (qCos(latitude) * qCos(declination))
                          - qTan(latitude) * qTan(declination);
    if (cosine < -1 || cosine > 1)
        return sun;  // the sun doesn't rise, or doesn't set, today
    const double hourAngle = qRadiansToDegrees(qAcos(cosine));
    const double riseUtc = 720 - 4 * (where.longitude + hourAngle) - equation;
    const double setUtc = 720 - 4 * (where.longitude - hourAngle) - equation;
    const QDateTime midnight(date, QTime(0, 0), QTimeZone::UTC);
    sun.sunrise = midnight.addSecs(qint64(riseUtc * 60)).toTimeZone(zone).time();
    sun.sunset = midnight.addSecs(qint64(setUtc * 60)).toTimeZone(zone).time();
    if (sun.sunset <= sun.sunrise)
        return Sun{};
    return sun;
}

namespace {

// The day's shape, between a rise and a set given in minutes after midnight
// (the set may pass the next one), at a moment in the same minutes.
Step stepBetween(double now, double rise, double set, const Range &range) {
    const double noon = (rise + set) / 2;
    // As (minute, share of the way from the night's white to the day's,
    // brightness): night until an hour before sunrise, daylight building to
    // noon, a long warm evening after sunset, and night again.
    struct Key {
        double minute;
        double kelvin;
        double brightness;
    };
    const auto white = [&](double share) { return range.night + (range.day - range.night) * share; };
    QList<Key> keys{
        {rise - 60, white(0), 40},       {rise + 60, white(0.545), 80}, {noon, white(1), 100},
        {set - 90, white(0.606), 100},   {set, white(0.242), 85},       {set + 150, white(0), 50},
        {set + 210, white(0), 40},
    };
    // On short winter days the keys can cross; keep them in order.
    for (int i = 1; i < keys.size(); ++i)
        keys[i].minute = std::max(keys[i].minute, keys[i - 1].minute + 1);

    Step step{range.night, 40};
    if (now <= keys.first().minute || now >= keys.last().minute)
        return step;  // night
    for (int i = 1; i < keys.size(); ++i) {
        if (now > keys[i].minute)
            continue;
        const Key &a = keys[i - 1], &b = keys[i];
        double t = (now - a.minute) / (b.minute - a.minute);
        t = t * t * (3 - 2 * t);  // smoothstep, so no step is ever abrupt
        step.kelvin = qRound((a.kelvin + (b.kelvin - a.kelvin) * t) / 50) * 50;
        step.brightness = qRound(a.brightness + (b.brightness - a.brightness) * t);
        break;
    }
    return step;
}

// The minute the user's night starts, after the day's start: past midnight
// when it is the earlier time of the two.
double nightMinute(const Hours &hours) {
    const double day = minutesOf(hours.dayStart);
    double night = minutesOf(hours.nightStart);
    if (night <= day)
        night += 24 * 60;
    return night;
}

} // namespace

Step stepAt(const QTime &time, const Sun &sun, const Range &range) {
    return stepBetween(minutesOf(time) + time.second() / 60.0, minutesOf(sun.sunrise), minutesOf(sun.sunset), range);
}

Step stepAt(double minute, const Hours &hours, const Range &range) {
    // The same shape as the sun's: the warm-up starts an hour before its
    // sunrise, and full night comes three and a half hours after its sunset.
    return stepBetween(minute, minutesOf(hours.dayStart) + 60, nightMinute(hours) - 210, range);
}

Step stepOn(const QDateTime &when, const Schedule &schedule, const Sun &sun, const Range &range) {
    const QTime time = when.time();
    if (!schedule.ownHours)
        return stepAt(time, sun, range);
    const double minute = minutesOf(time) + time.second() / 60.0;
    // Before the day starts, the evening before may not be over yet.
    const Hours &yesterday = schedule.hoursOn(when.date().addDays(-1));
    if (minute + 24 * 60 < nightMinute(yesterday))
        return stepAt(minute + 24 * 60, yesterday, range);
    return stepAt(minute, schedule.hoursOn(when.date()), range);
}

} // namespace circadian
