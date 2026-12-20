#pragma once

#include <QAction>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <functional>

class Backend;

// Glow in the Windows notification area, as the bar widget is on Omarchy:
// click to turn the lights on or off, right-click for each light, the
// circadian rhythm, opening the window, and starting with Windows.
class Tray : public QObject {
    Q_OBJECT

public:
    Tray(Backend *backend, std::function<void()> openWindow, QObject *parent = nullptr);

    void show() { m_icon.show(); }
    QMenu *menu() { return &m_menu; }
    QString toolTip() const { return m_icon.toolTip(); }
    // Rebuilds the menu from the lights as they are now.
    void rebuild();

    // Whether Glow starts, in the tray, when the user signs in to Windows.
    static bool startsWithSystem();
    static void setStartsWithSystem(bool on);

private:
    void updateIcon();
    QString lightName(int row) const;

    Backend *m_backend;
    std::function<void()> m_openWindow;
    QSystemTrayIcon m_icon;
    QMenu m_menu;
};
