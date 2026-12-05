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
#include <algorithm>
#include <cstring>
#include <DeviceAPOInfo.h>
#include <helpers/RegistryHelper.h>
#include <ObjBase.h>
#include <VoicemeeterAPOInfo.h>
#include <winsock2.h>

#include "DeviceSelector.h"
#include "ReceiveThread.h"
#include "RegistrationActivation.h"
#include "../Manager/DevLifecycleLock.h"
#include "../Manager/RecoveryAuthorization.h"
#include "../Manager/MigrationJournal.h"

namespace
{
int applyBatch(const QString& request)
{
	const auto records = request.split(';');
	const QRegularExpression syntax(QStringLiteral(
		R"(\A([IO]),(\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}),([01]),([01]),([012kv])\z)"));
	if (records.isEmpty() || records.size() > 64) return 2;
	QSet<QString> seen;
	QList<QRegularExpressionMatch> validated;
	for (const auto& record : records)
	{
		const auto row = syntax.match(record);
		const auto guid = row.captured(2).toLower();
		if (!row.hasMatch() || seen.contains(guid) || (row.captured(5) == "v" &&
			(row.captured(3) != "1" || row.captured(4) != "1"))) return 2;
		seen.insert(guid);
		validated.append(row);
	}
	const bool verifyOnly = std::all_of(validated.cbegin(), validated.cend(), [](const auto& row) { return row.captured(5) == "v"; });
    if (!activation::confirmRegistration(nullptr, validated.size(), verifyOnly)) return 1;
	QStringList failures, notes;
	int unchanged = 0;
	QList<activation::EndpointChange> changes;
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
			DeviceAPOInfo info;
			if (!activation::activeEndpoint(guid, capture) ||
				!info.load(guid.toStdWString()) || info.isInput() != capture || info.isInstalled() != before)
				throw RegistryException(L"The device or its APO registration changed.");
			name = QString::fromStdWString(info.getDeviceName()) + " " + guid;
			info.getSelectedInstallState() = info.getCurrentInstallState();
			if (enabled && mode != "k" && mode != "v")
				info.getSelectedInstallState().installMode = static_cast<DeviceAPOInfo::InstallMode>(mode.toInt());
			const auto desired = info.getSelectedInstallState();
			activation::EndpointChange change{guid, name, capture, enabled, desired};
			if (activation::changeRegistration(info, change)) changes.append(change);
			else ++unchanged;
			if (!change.recoveryNote.isEmpty()) notes.append(name + QStringLiteral(" - ") + change.recoveryNote);
		}
		catch (RegistryException& error) { failures.append(name + ": " + QString::fromStdWString(error.getMessage())); }
	}
	return activation::finishRegistration(nullptr, changes, unchanged, failures, notes);
}
}

int main(int argc, char* argv[])
{
	int result = 0;

	const bool bulk = argc > 1 && std::strcmp(argv[1], "--personalapo-batch") == 0;
	const bool scoped = bulk || (argc > 1 && std::strcmp(argv[1], "--personalapo-device") == 0);
	QStringList scopedArgs;
	int qtArgc = 1;
	char* qtArgv[] = {argv[0], nullptr};
	if (scoped)
	{
		if (argc != (bulk ? 3 : 5) || !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) return 2;
		for (const char* name : {"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_PLATFORM",
			"QT_QPA_GENERIC_PLUGINS", "QT_STYLE_OVERRIDE", "QT_QPA_PLATFORMTHEME",
			"QT_OPENGL_DLL", "QT_D3DCOMPILER_DLL"})
			qunsetenv(name);
		wchar_t executable[32768]{};
		const DWORD length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
		if (!length || length >= ARRAYSIZE(executable) ||
			!manager::authorization::protectedSelector(executable)) return 2;
		for (int i = 0; i < argc; ++i)
		{
			if (strnlen_s(argv[i], 4097) > 4096) return 2;
			scopedArgs.append(QString::fromLocal8Bit(argv[i]));
		}
		const QDir directory = QFileInfo(QString::fromWCharArray(executable)).absoluteDir();
		QCoreApplication::setLibraryPaths({directory.filePath("qt")});
	}
	else QCoreApplication::addLibraryPath("qt");

	QApplication app(scoped ? qtArgc : argc, scoped ? qtArgv : argv);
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
		const auto& args = scopedArgs;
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
		manager::DevLifecycleLock operation;
		if (!operation)
		{
			QMessageBox::warning(nullptr, "personalAPO", "Another APO installation or device operation is running.");
			return 2;
		}
		const auto protectedBin = manager::authorization::bin();
		if (!manager::authorization::recoveryUnblocked(protectedBin) || manager::migrationPending())
		{
			QMessageBox::warning(nullptr, "personalAPO", QStringLiteral("이전 복구 또는 장치 이전 결과부터 확인하세요."));
			return 2;
		}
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
