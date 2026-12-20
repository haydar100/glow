#pragma once

#include <QColor>
#include <QDateTime>
#include <functional>
#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUdpSocket>

#include "circadian.h"
#include "lightmodel.h"

// Finds the WiZ bulbs on the local network and drives them. Every action
// takes a row in `lights`, or -1 for all of them.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(LightModel *lights READ lights CONSTANT)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    // "" when all is well, "network" with no local network to scan, "socket"
    // when no UDP socket could be opened.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    // The scenes a white-only light can run.
    Q_PROPERTY(QVariantList whiteScenes READ whiteScenes CONSTANT)
    // The circadian rhythm now, and over the day: a color for each half hour,
    // and how far through the day it is (0 to 1).
    Q_PROPERTY(int circadianKelvin READ circadianKelvin NOTIFY circadianChanged)
    Q_PROPERTY(int circadianBrightness READ circadianBrightness NOTIFY circadianChanged)
    Q_PROPERTY(QString sunrise READ sunrise NOTIFY circadianChanged)
    Q_PROPERTY(QString sunset READ sunset NOTIFY circadianChanged)
    Q_PROPERTY(QVariantList circadianDay READ circadianDay NOTIFY circadianChanged)
    Q_PROPERTY(double dayProgress READ dayProgress NOTIFY circadianChanged)
    // The rhythm's warmest white, at night, and its coolest, around noon.
    Q_PROPERTY(int nightKelvin READ nightKelvin WRITE setNightKelvin NOTIFY circadianChanged)
    Q_PROPERTY(int dayKelvin READ dayKelvin WRITE setDayKelvin NOTIFY circadianChanged)
    // When the rhythm's day happens: by the sun, or by the user's own hours
    // (in minutes after midnight), with other hours at weekends if they like.
    Q_PROPERTY(bool ownHours READ ownHours WRITE setOwnHours NOTIFY circadianChanged)
    Q_PROPERTY(bool weekendHours READ weekendHours WRITE setWeekendHours NOTIFY circadianChanged)
    Q_PROPERTY(int dayStart READ dayStart NOTIFY circadianChanged)
    Q_PROPERTY(int nightStart READ nightStart NOTIFY circadianChanged)
    Q_PROPERTY(int weekendDayStart READ weekendDayStart NOTIFY circadianChanged)
    Q_PROPERTY(int weekendNightStart READ weekendNightStart NOTIFY circadianChanged)

public:
    // Tests pass a temp folder for the saved names and a port of their own.
    explicit Backend(const QString &configDirectory = {}, quint16 port = 0, QObject *parent = nullptr);

    LightModel *lights() { return &m_lights; }
    bool scanning() const { return m_scanning; }
    QString problem() const { return m_problem; }
    QVariantList whiteScenes() const;
    int circadianKelvin() const { return currentStep().kelvin; }
    int circadianBrightness() const { return currentStep().brightness; }
    QString sunrise() const;
    QString sunset() const;
    QVariantList circadianDay() const;
    double dayProgress() const;
    int nightKelvin() const { return m_range.night; }
    int dayKelvin() const { return m_range.day; }
    void setNightKelvin(int kelvin);
    void setDayKelvin(int kelvin);
    bool ownHours() const { return m_schedule.ownHours; }
    void setOwnHours(bool own);
    bool weekendHours() const { return m_schedule.weekendHours; }
    void setWeekendHours(bool own);
    int dayStart() const { return minutes(m_schedule.week.dayStart); }
    int nightStart() const { return minutes(m_schedule.week.nightStart); }
    int weekendDayStart() const { return minutes(m_schedule.weekend.dayStart); }
    int weekendNightStart() const { return minutes(m_schedule.weekend.nightStart); }

    // Sets the weekday or weekend hours, in minutes after midnight (either
    // may pass it, and is taken round the clock). Hours that leave too short
    // or too long a day change nothing and answer false.
    Q_INVOKABLE bool setHours(bool weekend, int dayStart, int nightStart);
    Q_INVOKABLE bool validHours(int dayStart, int nightStart) const;
    // A time of day, in minutes after midnight, as the language writes it.
    // QML passes translator.language too, only so a binding writes it again
    // when the language changes.
    Q_INVOKABLE QString timeText(int minutes, const QString &language = {}) const;

    // Tests set the time and place; otherwise the clock and the system time
    // zone's main city.
    void setClock(std::function<QDateTime()> now) { m_now = std::move(now); emit circadianChanged(); }
    void setLocation(const circadian::Location &where) { m_location = where; emit circadianChanged(); }
    // Called with whether any light follows the rhythm, whenever that may
    // have changed, to keep the background job that moves them in step.
    void setScheduler(std::function<void(bool)> scheduler) { m_scheduler = std::move(scheduler); }
    // How many lights follow the rhythm, from what was saved.
    int circadianCount() const { return int(m_circadian.size()); }
    // Moves every light that follows the rhythm, and is on, to its step now.
    // A light that has been changed since (from a phone, say) stops following.
    void applyCircadian();

    // Replaces the addresses a scan asks, which are otherwise every host on
    // each local IPv4 network.
    void setScanTargets(const QList<QHostAddress> &targets) { m_scanTargets = targets; }

    Q_INVOKABLE void scan();
    // Asks only the addresses the lights had last time; returns how many.
    int probeKnown();
    // Sends what is queued now rather than a moment later.
    void flushNow() { m_flushTimer.stop(); flush(); }
    // Whether every change sent has been confirmed by its light.
    bool settled() const { return m_unconfirmed.isEmpty(); }
    // Asks every known light how it is now; lights that don't answer are
    // shown as not responding.
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setPower(int row, bool on);
    Q_INVOKABLE void togglePower(int row);
    Q_INVOKABLE void setBrightness(int row, int brightness);
    Q_INVOKABLE void stepBrightness(int row, int step);
    Q_INVOKABLE void setTemperature(int row, int kelvin);
    Q_INVOKABLE void setColor(int row, const QColor &color);
    Q_INVOKABLE void setScene(int row, int scene);
    Q_INVOKABLE void rename(int row, const QString &name);
    Q_INVOKABLE void setCircadian(int row, bool on);

signals:
    void scanningChanged();
    // A light answered a getPilot (and so is in `lights`, up to date).
    void lightAnswered();
    // The last unconfirmed change has been confirmed.
    void allSettled();
    void circadianChanged();
    void problemChanged();

private:
    void read(QUdpSocket *socket);
    void handle(const QHostAddress &from, const QJsonObject &message);
    void send(const QString &ip, const QByteArray &datagram);
    // Collects the changes for each light and sends them as one setPilot a
    // moment later, so dragging a slider doesn't flood the bulbs.
    void queue(int row, const QJsonObject &params);
    void flush();
    QList<int> rows(int row) const;
    QList<QHostAddress> sweepTargets() const;
    void sendNextBatch();
    void setScanning(bool scanning);
    void setProblem(const QString &problem);
    void loadSaved();
    circadian::Step currentStep() const;
    circadian::Sun sunToday() const;
    void applyCircadianTo(int row);
    // One light's step; true when it stopped following because it was changed elsewhere.
    bool stepCircadian(int row);
    // Stops the rhythm on a light the user has just changed by hand.
    void stopCircadian(int row);
    void circadianSetChanged();
    void save() const;

    QString m_configFile;
    quint16 m_port;
    QUdpSocket m_socket;
    QUdpSocket m_sweepSocket;
    LightModel m_lights;
    QList<QHostAddress> m_scanTargets;
    QList<QHostAddress> m_pendingSweep;
    QTimer m_sweepTimer;
    QTimer m_scanEnd;
    bool m_scanning = false;
    QString m_problem;
    QHash<QString, QJsonObject> m_outgoing;  // by IP
    QTimer m_flushTimer;
    QSet<QString> m_awaiting;  // MACs asked in a refresh that haven't answered
    QTimer m_refreshEnd;
    QHash<QString, QString> m_savedNames;  // by MAC
    QHash<QString, QString> m_savedIps;    // by MAC
    // Changes sent and not yet confirmed, by IP, to send once more if the
    // datagram was lost.
    QHash<QString, QByteArray> m_unconfirmed;
    QTimer m_resendTimer;
    // The lights that follow the rhythm, by MAC, with the step last sent
    // (kelvin 0 before the first), to tell a change made elsewhere.
    struct CircadianState {
        int kelvin = 0;
        int brightness = 0;
    };
    QHash<QString, CircadianState> m_circadian;
    QTimer m_circadianTimer;
    std::function<QDateTime()> m_now = [] { return QDateTime::currentDateTime(); };
    circadian::Location m_location;
    circadian::Range m_range;
    circadian::Schedule m_schedule;
    static int minutes(const QTime &time) { return time.hour() * 60 + time.minute(); }
    void rhythmChanged();
    // Dragging a slider saves once it rests, not at every step.
    QTimer m_saveTimer;
    std::function<void(bool)> m_scheduler;
    bool m_circadianDirty = false;
};
