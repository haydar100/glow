#include "lightmodel.h"

#include "wiz.h"

bool Light::hasColor() const {
    return wiz::moduleHasColor(module);
}

bool Light::hasTemperature() const {
    return wiz::moduleHasTemperature(module);
}

QString Light::mode() const {
    if (color.isValid())
        return "color";
    if (scene > 0 && !wiz::isStaticWhiteScene(scene))
        return "scene";
    return "white";
}

QColor Light::glow() const {
    if (color.isValid())
        return color;
    // A running scene has no one color; a warm white stands in for it.
    return wiz::kelvinToColor(mode() == "scene" ? 2700 : temperature);
}

int LightModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant LightModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= count())
        return {};
    const Light &light = m_lights.at(index.row());
    switch (role) {
    case MacRole: return light.mac;
    case IpRole: return light.ip;
    case NameRole: return light.name;
    case OnRole: return light.on;
    case BrightnessRole: return light.brightness;
    case TemperatureRole: return light.temperature;
    case ColorRole: return light.color.isValid() ? light.color : QColor(Qt::white);
    case SceneRole: return light.scene;
    case ModeRole: return light.mode();
    case GlowRole: return light.glow();
    case HasColorRole: return light.hasColor();
    case HasTemperatureRole: return light.hasTemperature();
    case ReachableRole: return light.reachable;
    case CircadianRole: return light.circadian;
    }
    return {};
}

QHash<int, QByteArray> LightModel::roleNames() const {
    return {
        {MacRole, "mac"},
        {IpRole, "ip"},
        {NameRole, "name"},
        {OnRole, "lit"},
        {BrightnessRole, "brightness"},
        {TemperatureRole, "temperature"},
        {ColorRole, "lightColor"},
        {SceneRole, "scene"},
        {ModeRole, "mode"},
        {GlowRole, "glow"},
        {HasColorRole, "hasColor"},
        {HasTemperatureRole, "hasTemperature"},
        {ReachableRole, "reachable"},
        {CircadianRole, "circadian"},
    };
}

bool LightModel::anyOn() const {
    return std::any_of(m_lights.begin(), m_lights.end(), [](const Light &l) { return l.on && l.reachable; });
}

int LightModel::brightness() const {
    // The average of the lights that are on, as that is what the room shows.
    int sum = 0, n = 0;
    for (const Light &l : m_lights)
        if (l.on) {
            sum += l.brightness;
            ++n;
        }
    return n ? qRound(double(sum) / n) : 100;
}

bool LightModel::anyColor() const {
    return std::any_of(m_lights.begin(), m_lights.end(), [](const Light &l) { return l.hasColor(); });
}

bool LightModel::anyTemperature() const {
    return std::any_of(m_lights.begin(), m_lights.end(), [](const Light &l) { return l.hasTemperature(); });
}

bool LightModel::allCircadian() const {
    return !m_lights.isEmpty() && std::all_of(m_lights.begin(), m_lights.end(), [](const Light &l) { return l.circadian; });
}

bool LightModel::anyCircadian() const {
    return std::any_of(m_lights.begin(), m_lights.end(), [](const Light &l) { return l.circadian; });
}

int LightModel::indexOfMac(const QString &mac) const {
    for (int i = 0; i < count(); ++i)
        if (m_lights.at(i).mac == mac)
            return i;
    return -1;
}

int LightModel::indexOfIp(const QString &ip) const {
    for (int i = 0; i < count(); ++i)
        if (m_lights.at(i).ip == ip)
            return i;
    return -1;
}

int LightModel::add(const Light &light) {
    // Named lights first, alphabetically; unnamed ones after, in the order
    // they answered, so a scan never shuffles what the user is looking at.
    int row = count();
    if (!light.name.isEmpty()) {
        row = 0;
        while (row < count() && !m_lights.at(row).name.isEmpty()
               && QString::localeAwareCompare(m_lights.at(row).name, light.name) <= 0)
            ++row;
    }
    beginInsertRows({}, row, row);
    m_lights.insert(row, light);
    endInsertRows();
    emit countChanged();
    emit summaryChanged();
    return row;
}
