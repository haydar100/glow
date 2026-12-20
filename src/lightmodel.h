#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QList>

struct Light {
    QString mac;
    QString ip;
    QString name;    // empty until the user names it
    QString module;  // empty until getSystemConfig answers
    bool on = false;
    int brightness = 100;
    int temperature = 4200;
    QColor color;    // valid while the bulb shows a color
    int scene = 0;
    bool reachable = true;
    bool circadian = false;  // follows Glow's circadian rhythm

    bool hasColor() const;
    bool hasTemperature() const;
    // "white", "color" or "scene": what the bulb is showing now.
    QString mode() const;
    // How the light looks in the room, for the list's swatch.
    QColor glow() const;
};

// The bulbs found on the network, for the window's list, with a summary of
// them all for the "All lights" row.
class LightModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool anyOn READ anyOn NOTIFY summaryChanged)
    Q_PROPERTY(int brightness READ brightness NOTIFY summaryChanged)
    Q_PROPERTY(bool anyColor READ anyColor NOTIFY summaryChanged)
    Q_PROPERTY(bool anyTemperature READ anyTemperature NOTIFY summaryChanged)
    // Whether every light follows the circadian rhythm, and whether any does.
    Q_PROPERTY(bool allCircadian READ allCircadian NOTIFY summaryChanged)
    Q_PROPERTY(bool anyCircadian READ anyCircadian NOTIFY summaryChanged)

public:
    enum Role {
        MacRole = Qt::UserRole + 1,
        IpRole,
        NameRole,
        OnRole,
        BrightnessRole,
        TemperatureRole,
        ColorRole,
        SceneRole,
        ModeRole,
        GlowRole,
        HasColorRole,
        HasTemperatureRole,
        ReachableRole,
        CircadianRole,
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_lights.size()); }
    bool anyOn() const;
    int brightness() const;
    bool anyColor() const;
    bool anyTemperature() const;
    bool allCircadian() const;
    bool anyCircadian() const;

    const QList<Light> &lights() const { return m_lights; }
    int indexOfMac(const QString &mac) const;
    int indexOfIp(const QString &ip) const;
    // Adds the light, kept in the order the user sees: named lights by name,
    // then the rest as they were found. Returns its row.
    int add(const Light &light);
    // Changes a light in place through `change`, and tells the views.
    template <typename F> void update(int row, F change) {
        if (row < 0 || row >= count())
            return;
        change(m_lights[row]);
        const QModelIndex at = index(row);
        emit dataChanged(at, at);
        emit summaryChanged();
    }

signals:
    void countChanged();
    void summaryChanged();

private:
    QList<Light> m_lights;
};
