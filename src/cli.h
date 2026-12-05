#pragma once

#include <QStringList>

// Headless CLI handler invoked before GUI startup for status, devices, check, preset, and skill commands.
class Cli {
public:
    static bool shouldHandleArgs(const QStringList &args);
    static int run(const QStringList &args, const QString &configDir = {});
};
