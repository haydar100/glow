#pragma once

#include <QColor>
#include <QJsonObject>
#include <QString>

// The WiZ local protocol: JSON datagrams to UDP port 38899 on the bulb, each
// answered by one datagram from the same port. No account or cloud is needed.
namespace wiz {

constexpr quint16 Port = 38899;

// What a getPilot reply says about a bulb's light.
struct Pilot {
    bool valid = false;
    QString mac;
    bool on = false;
    int brightness = 100;  // 10 to 100
    int temperature = 0;   // kelvin, 0 when the bulb is showing a color
    QColor color;          // invalid unless the bulb is showing a color
    int scene = 0;         // 0 when no scene is running
};

QByteArray request(const QString &method, const QJsonObject &params = {});
Pilot parsePilot(const QJsonObject &result);

// What the module name from getSystemConfig says the bulb can do:
// "ESP24_SHRGBC_01" is full color, "ESP14_SHTW1C_01" tunable white,
// "ESP06_SHDW1_01" dimmable only.
bool moduleHasColor(const QString &module);
bool moduleHasTemperature(const QString &module);

// The scenes a white-only bulb can run; a color bulb runs every scene.
bool isWhiteScene(int scene);
// Scenes that are a fixed white rather than something that moves.
bool isStaticWhiteScene(int scene);

// A display color for a white of this temperature, so the list can show the
// light as it looks in the room.
QColor kelvinToColor(int kelvin);

} // namespace wiz
