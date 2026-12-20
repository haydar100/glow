#include "wiz.h"

#include <QJsonDocument>
#include <QtMath>

namespace wiz {

QByteArray request(const QString &method, const QJsonObject &params) {
    return QJsonDocument(QJsonObject{{"method", method}, {"params", params}}).toJson(QJsonDocument::Compact);
}

Pilot parsePilot(const QJsonObject &result) {
    Pilot pilot;
    if (!result.contains("state"))
        return pilot;
    pilot.valid = true;
    pilot.mac = result.value("mac").toString();
    pilot.on = result.value("state").toBool();
    pilot.brightness = qBound(10, result.value("dimming").toInt(100), 100);
    pilot.scene = result.value("sceneId").toInt();
    if (result.contains("r") || result.contains("g") || result.contains("b"))
        pilot.color = QColor(qBound(0, result.value("r").toInt(), 255), qBound(0, result.value("g").toInt(), 255),
                             qBound(0, result.value("b").toInt(), 255));
    else
        pilot.temperature = result.value("temp").toInt();
    return pilot;
}

bool moduleHasColor(const QString &module) {
    return module.contains("RGB", Qt::CaseInsensitive);
}

bool moduleHasTemperature(const QString &module) {
    return moduleHasColor(module) || module.contains("TW", Qt::CaseInsensitive);
}

bool isWhiteScene(int scene) {
    // Cozy, Wake up, Bedtime, Warm white, Daylight, Cool white, Night light,
    // Focus, Relax, TV time, Candlelight, Golden white.
    static const QList<int> white{6, 9, 10, 11, 12, 13, 14, 15, 16, 18, 29, 30};
    return white.contains(scene);
}

bool isStaticWhiteScene(int scene) {
    return scene == 11 || scene == 12 || scene == 13;
}

QColor kelvinToColor(int kelvin) {
    // Tanner Helland's fit of the black-body curve, good from 1000 K to 40000 K.
    const double t = qBound(1000, kelvin, 40000) / 100.0;
    double r, g, b;
    if (t <= 66) {
        r = 255;
        g = 99.4708025861 * qLn(t) - 161.1195681661;
        b = t <= 19 ? 0 : 138.5177312231 * qLn(t - 10) - 305.0447927307;
    } else {
        r = 329.698727446 * qPow(t - 60, -0.1332047592);
        g = 288.1221695283 * qPow(t - 60, -0.0755148492);
        b = 255;
    }
    return QColor(qBound(0, qRound(r), 255), qBound(0, qRound(g), 255), qBound(0, qRound(b), 255));
}

} // namespace wiz
