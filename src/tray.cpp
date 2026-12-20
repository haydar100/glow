#include "tray.h"

#include <QCoreApplication>
#include <QDir>
#include <QIcon>
#include <QSettings>

#include "backend.h"

namespace {

#ifdef Q_OS_WIN
// Where Windows keeps the programs it starts at sign-in, for this user.
const QString RunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#endif

// PNGs rather than the SVG, which would need Qt's SVG plugin at run time.
QIcon trayIcon(const QString &state) {
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64})
        icon.addFile(QString(":/tray/%1-%2.png").arg(state).arg(size), QSize(size, size));
    return icon;
}

} // namespace

Tray::Tray(Backend *backend, std::function<void()> openWindow, QObject *parent)
    : QObject(parent), m_backend(backend), m_openWindow(std::move(openWindow)) {
    m_icon.setContextMenu(&m_menu);

    // The menu is built as it opens, after asking the lights how they are,
    // so it never shows a state from hours ago.
    connect(&m_menu, &QMenu::aboutToShow, this, [this] {
        m_backend->refresh();
        rebuild();
    });
    connect(&m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            m_backend->togglePower(-1);
        else if (reason == QSystemTrayIcon::MiddleClick)
            m_openWindow();
    });

    LightModel *lights = m_backend->lights();
    connect(lights, &LightModel::summaryChanged, this, &Tray::updateIcon);
    connect(lights, &LightModel::countChanged, this, &Tray::updateIcon);
    // A light that answers while the menu is open shows up in it.
    connect(lights, &QAbstractItemModel::dataChanged, this, [this] {
        if (m_menu.isVisible())
            rebuild();
    });
    updateIcon();
    rebuild();
}

QString Tray::lightName(int row) const {
    const Light &light = m_backend->lights()->lights().at(row);
    if (!light.name.isEmpty())
        return light.name;
    const QString tag = light.mac.right(4).toUpper();
    if (light.hasColor())
        return tr("Color light %1").arg(tag);
    if (light.hasTemperature())
        return tr("White light %1").arg(tag);
    return tr("Light %1").arg(tag);
}

void Tray::updateIcon() {
    LightModel *lights = m_backend->lights();
    m_icon.setIcon(trayIcon(lights->anyOn() ? "on" : "off"));
    int on = 0;
    for (const Light &light : lights->lights())
        on += light.on && light.reachable;
    m_icon.setToolTip(lights->count() == 0 ? tr("No lights found")
                      : on > 0              ? tr("%1 of %2 lights on").arg(on).arg(lights->count())
                                            : tr("Lights off"));
}

void Tray::rebuild() {
    m_menu.clear();
    LightModel *lights = m_backend->lights();

    if (lights->count() == 0) {
        m_menu.addAction(tr("No lights found"))->setEnabled(false);
        m_menu.addAction(tr("Search again"), m_backend, &Backend::scan);
    } else {
        if (lights->count() > 1) {
            QAction *all = m_menu.addAction(tr("All lights"));
            all->setCheckable(true);
            all->setChecked(lights->anyOn());
            connect(all, &QAction::triggered, m_backend, [this](bool on) { m_backend->setPower(-1, on); });
        }
        for (int row = 0; row < lights->count(); ++row) {
            const Light &light = lights->lights().at(row);
            QAction *action = m_menu.addAction(light.reachable ? lightName(row) : tr("%1 (not responding)").arg(lightName(row)));
            action->setCheckable(true);
            action->setChecked(light.on && light.reachable);
            action->setEnabled(light.reachable);
            connect(action, &QAction::triggered, m_backend, [this, row](bool on) { m_backend->setPower(row, on); });
        }
        m_menu.addSeparator();
        QAction *rhythm = m_menu.addAction(tr("Circadian rhythm"));
        rhythm->setObjectName("circadian");
        rhythm->setCheckable(true);
        rhythm->setChecked(lights->allCircadian());
        connect(rhythm, &QAction::triggered, m_backend, [this](bool on) { m_backend->setCircadian(-1, on); });
    }

    m_menu.addSeparator();
    m_menu.addAction(tr("Open Glow"), this, [this] { m_openWindow(); });
#ifdef Q_OS_WIN
    QAction *start = m_menu.addAction(tr("Start with Windows"));
    start->setCheckable(true);
    start->setChecked(startsWithSystem());
    connect(start, &QAction::triggered, this, [](bool on) { setStartsWithSystem(on); });
#endif
    m_menu.addAction(tr("Quit Glow"), qApp, &QCoreApplication::quit);
}

bool Tray::startsWithSystem() {
#ifdef Q_OS_WIN
    return QSettings(RunKey, QSettings::NativeFormat).contains("Glow");
#else
    return false;
#endif
}

void Tray::setStartsWithSystem(bool on) {
#ifdef Q_OS_WIN
    QSettings run(RunKey, QSettings::NativeFormat);
    if (on)
        run.setValue("Glow", "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --tray");
    else
        run.remove("Glow");
#else
    Q_UNUSED(on)
#endif
}
