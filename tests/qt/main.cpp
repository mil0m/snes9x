// Qt widget tests for the corruption panel. They run on Qt's offscreen platform,
// so they need no screen; set CORRUPT_SHOTS_DIR to also write PNGs of the dialogs.
#define DOCTEST_CONFIG_IMPLEMENT
#include "doctest/doctest.h"

#include <QApplication>
#include <QLocale>
#include <cstdlib>

int main(int argc, char **argv)
{
    setenv("QT_QPA_PLATFORM", "offscreen", 0);
    QApplication app(argc, argv);
    // The tests check numbers as text ("1,000", "18.6 s"): one locale for them, whatever the
    // machine's region is (Qt on macOS takes it from System Settings, not LANG).
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    doctest::Context context(argc, argv);
    return context.run();
}
