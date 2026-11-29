#include "../PersonalUI/Theme.h"

#include <QApplication>
#include <QKeyEvent>
#include <cstdlib>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    ui::setSystemFont();
    ui::ToggleSwitch control("Enable");
    const auto require = [](bool condition) { if (!condition) std::abort(); };
    int transitions = 0;
    QObject::connect(&control, &QCheckBox::toggled, [&] { ++transitions; });
    for (const bool dark : {false, true})
    {
        ui::applyTheme(control, dark);
        control.resize(control.sizeHint());
        control.show();
        control.setFocus(Qt::TabFocusReason);
        app.processEvents();
        const bool previous = control.isChecked();
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(&control, &press);
        QApplication::sendEvent(&control, &release);
        require(control.isChecked() != previous && !control.grab().isNull());
    }
    require(transitions == 2);
}
