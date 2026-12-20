#pragma once

#include <QStringList>

// glow's commands that need no window: `glow status`, `glow on`, `glow off`
// and `glow toggle`, each optionally for one light and with --json. They are
// what the Omarchy bar widget runs.
namespace cli {

// Whether these arguments are a command rather than a request for the window.
bool isCommand(const QStringList &arguments);
// Runs the command and returns the exit code: 0 done, 1 failed (on stderr).
int run(const QStringList &arguments, const QString &configDirectory = {}, quint16 port = 0,
        const QString &instanceName = {});

} // namespace cli
