/*
	This file is part of EqualizerAPO, a system-wide equalizer.
	Copyright (C) 2024  Jonas Thedering

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License along
	with this program; if not, write to the Free Software Foundation, Inc.,
	51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
*/

#include "stdafx.h"

#include <QtWidgets/QApplication>
#include <QFileInfo>
#include <QDir>
#include <QMessageBox>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <cstring>
#include <DeviceAPOInfo.h>
#include <helpers/RegistryHelper.h>
#include <ObjBase.h>
#include <VoicemeeterAPOInfo.h>
#include <winsock2.h>

#include "DeviceSelector.h"
#include "ReceiveThread.h"

namespace
{
int applyBatch(const QString& request)
{
	const auto records = request.split(';');
	const QRegularExpression syntax(QStringLiteral(
		R"(\A([IO]),(\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}),([01]),([01]),([012k])\z)"));
	if (records.isEmpty() || records.size() > 64) return 2;
	QSet<QString> seen;
	QList<QRegularExpressionMatch> validated;
	for (const auto& record : records)
	{
		const auto row = syntax.match(record);
		const auto guid = row.captured(2).toLower();
		if (!row.hasMatch() || seen.contains(guid)) return 2;
		seen.insert(guid);
		validated.append(row);
	}
	QStringList failures;
	int successes = 0;
	for (const auto& row : validated)
	{
		const bool capture = row.captured(1) == "I";
		const auto guid = row.captured(2);
		const bool before = row.captured(3) == "1";
		const bool enabled = row.captured(4) == "1";
		const auto mode = row.captured(5);
		QString name = guid;
		try
		{
			const auto key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\" +
				std::wstring(capture ? L"Capture\\" : L"Render\\") + guid.toStdWString();
			DWORD state{}, size = sizeof(state);
			DeviceAPOInfo info;
			if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"DeviceState", RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
					nullptr, &state, &size) != ERROR_SUCCESS || state != 1 ||
				!info.load(guid.toStdWString()) || info.isInput() != capture || info.isInstalled() != before)
				throw RegistryException(L"The device or its APO registration changed.");
			name = QString::fromStdWString(info.getDeviceName()) + " " + guid;
			info.getSelectedInstallState() = info.getCurrentInstallState();
			if (enabled && mode != "k")
				info.getSelectedInstallState().installMode = static_cast<DeviceAPOInfo::InstallMode>(mode.toInt());
			if (enabled && !before) info.install();
			else if (!enabled && before) info.uninstall();
			else if (enabled && (info.hasChanges() || info.isEnhancementsDisabled())) info.reinstall();
			DeviceAPOInfo after;
			if (!after.load(guid.toStdWString()) || after.isInput() != capture || after.isInstalled() != enabled ||
				(enabled && mode != "k" && after.getCurrentInstallState().installMode != mode.toInt()))
				throw RegistryException(L"Could not verify the requested APO registration.");
			++successes;
		}
		catch (RegistryException& error) { failures.append(name + ": " + QString::fromStdWString(error.getMessage())); }
	}
	const auto summary = QStringLiteral("Devices updated: %1. Failed: %2.\nIf effects do not load, reopen the audio app or restart Windows manually.")
		.arg(successes).arg(failures.size());
	if (failures.isEmpty()) QMessageBox::information(nullptr, "personalAPO", summary);
	else
	{
		QMessageBox details(QMessageBox::Warning, "personalAPO", summary);
		details.setDetailedText(failures.join('\n'));
		details.exec();
	}
	return failures.isEmpty() ? 0 : 2;
}
}

int main(int argc, char* argv[])
{
	int result = 0;

	const bool bulk = argc > 1 && std::strcmp(argv[1], "--personalapo-batch") == 0;
	const bool scoped = bulk || (argc > 1 && std::strcmp(argv[1], "--personalapo-device") == 0);
	if (scoped)
	{
		if (argc != (bulk ? 3 : 5) || !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) return 2;
		for (const char* name : {"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_PLATFORM",
			"QT_QPA_GENERIC_PLUGINS", "QT_STYLE_OVERRIDE", "QT_QPA_PLATFORMTHEME"})
			qunsetenv(name);
		wchar_t executable[32768]{};
		const DWORD length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
		if (!length || length >= ARRAYSIZE(executable)) return 2;
		const QDir directory = QFileInfo(QString::fromWCharArray(executable)).absoluteDir();
		QCoreApplication::setLibraryPaths({directory.filePath("qt")});
	}
	else QCoreApplication::addLibraryPath("qt");

	QApplication app(argc, argv);
	if (QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark)
		app.setStyle("fusion");

	QLocale::setDefault(QLocale::system());

	QTranslator qtTranslator;
	if (qtTranslator.load(QLocale(), ":/translations/qtbase", "_"))
		app.installTranslator(&qtTranslator);

	QTranslator deviceSelectorTranslator;
	if (deviceSelectorTranslator.load(QLocale(), ":/translations/DeviceSelector", "_"))
		app.installTranslator(&deviceSelectorTranslator);

	if (scoped)
	{
		const auto args = app.arguments();
		const QRegularExpression guid(QStringLiteral(R"(\A\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}\z)"));
		bool valid = false;
		try
		{
			using RH = RegistryHelper;
			const std::wstring key = L"HKEY_LOCAL_MACHINE\\SOFTWARE\\EqualizerAPO";
			const auto programFiles = RH::readValue(
				L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion", L"ProgramFilesDir");
			const auto protectedBin = QDir(QString::fromStdWString(programFiles)).filePath("personalAPO-Dev/bin");
			valid = (bulk ? (args.size() == 3 && args.value(2).size() <= 4096) :
				(args.size() == 5 && guid.match(args.value(2)).hasMatch() &&
				 (args.value(3) == "input" || args.value(3) == "output") &&
				 (args.value(4) == "manage" || args.value(4) == "remove"))) &&
				RH::readDWORDValue(key, L"PersonalApoDev") == 1 &&
				QDir::fromNativeSeparators(QString::fromStdWString(RH::readValue(key, L"InstallPath")))
					.compare(protectedBin, Qt::CaseInsensitive) == 0 &&
				app.applicationDirPath().compare(protectedBin, Qt::CaseInsensitive) == 0 &&
				DeviceAPOInfo::checkAPORegistration(false) && (!bulk || DeviceAPOInfo::checkProtectedAudioDG(false));
			for (const auto& id : {EQUALIZERAPO_PRE_MIX_GUID, EQUALIZERAPO_POST_MIX_GUID})
			{
				if (!valid) break;
				const auto com = L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Classes\\CLSID\\" +
					RH::getGuidString(id) + L"\\InprocServer32";
				const auto dll = QDir::fromNativeSeparators(QString::fromStdWString(RH::readValue(com, L"")));
				valid = dll.compare(QDir(protectedBin).filePath("EqualizerAPO.dll"), Qt::CaseInsensitive) == 0;
			}
		}
		catch (const RegistryException&) { valid = false; }
		if (!valid)
		{
			QMessageBox::critical(nullptr, "personalAPO", "Invalid endpoint request or development APO installation.");
			return 2;
		}
		const HANDLE operation = CreateMutexW(nullptr, FALSE, L"Global\\personalAPO.DevLifecycle.v1");
		if (!operation) return 2;
		const auto closeOperation = qScopeGuard([&] { CloseHandle(operation); });
		const auto acquired = WaitForSingleObject(operation, 0);
		if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED)
		{
			QMessageBox::warning(nullptr, "personalAPO", "Another APO installation or device operation is running.");
			return 2;
		}
		const auto releaseOperation = qScopeGuard([&] { ReleaseMutex(operation); });
		if (bulk) return applyBatch(args.at(2));
		DeviceSelector dialog(nullptr, args.at(2), args.at(3) == "input", args.at(4) == "remove");
		dialog.show();
		return app.exec();
	}

	if (app.arguments().contains("/u"))
	{
		for (int index = 0; index <= 1; index++)
		{
			std::vector<std::shared_ptr<AbstractAPOInfo>> apoInfos = DeviceAPOInfo::loadAllInfos(index == 1);

			for (std::shared_ptr<AbstractAPOInfo>& apoInfo : apoInfos)
			{
				try
				{
					if (apoInfo->isInstalled())
						apoInfo->uninstall();
				}
				catch (RegistryException e)
				{
					QMessageBox::critical(nullptr, DeviceSelector::tr("Error while accessing the registry"),
						QString::fromStdWString(e.getMessage()));
					result = -1;
				}
			}
		}

		VoicemeeterAPOInfo::ensureVoicemeeterClientRunning();
	}
	else
	{
		DeviceSelector dialog;
		dialog.show();
		result = app.exec();
	}

	return result;
}
