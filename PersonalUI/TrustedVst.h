#pragma once
#include <QString>
namespace ui
{
QString protectedVstRoot();
QString trustedPluginPath(const QString& relative);
bool isVst2X64File(const QString& path);
bool validPluginState(const QString& state);
}
