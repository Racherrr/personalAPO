#pragma once
#include "LiveApplyState.h"
#include "Core/Devices/ManagerClient.h"
#include "Core/Editing/NodeHistory.h"
#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QMainWindow>
#include <QPointer>
#include <functional>

#ifdef Q_OS_WIN
struct tagMSG;
#endif

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QScrollArea;
class QDialog;
class QToolButton;
class QVBoxLayout;

namespace ui
{
class NodePanel;
class CycleNotice;
class ComparisonWindow;

class Window : public QMainWindow
{
public:
    Window(const QString& directory, const QString& snapshot, bool background = false);
    void onManagerChanged();
    void closeForExit();
    void activate(const QString& request);
#ifdef Q_OS_WIN
    bool managerRequestedExit() const;
#endif

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
#ifdef Q_OS_WIN
    void toggleMaximize();
    void updateMaximizeButton();
    void changeEvent(QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif
    QString deviceName(const Endpoint& device) const;
    bool saveAlias(const QString& key, const QString& alias);
    void loadAliases();
    bool save();
    void initializeEditor();
    void configureCycle();
    void cyclePreset();
    void hideCycleNotice();
    void showCycleNotice(const QString& title, const QString& detail);
    QTimer cycleTimer_;
    CycleNotice* cycleNotice_{};
    QToolButton* cycleButton_{};
    bool initializing_{};
    void createDevicesPage();
    void openComparison();
    bool closeComparison();
    void themeComparison();
    void checkComparisonEndpoint();
    bool configurationReserved() const { return comparisonOwnsConfig_ || configurationRecoveryBlocked_; }
    void syncRecoveryMode();
    void changeRecoveryMode(int mode);
    bool recoveryModePending_{};
    void applyBundleDefaults();
    void recoverManagedState();
    void reconcileSavedEdits();
    void refreshDevices();
    void rebuildDeviceRows();
    void openBatchDevices(const QString& selected = {});
    void openDeviceSelector(const QString& id, bool remove = false, const QString& batch = {}, const QString& migrationTicket = {});
    void migrateEndpoint(const QString& verifiedTicket = {});
    bool restoreMigration();
    void reloadMigratedSettings(const QString& preferred = {});
    bool powered(const QString& id) const;
    void queueApply();
    void applyPending();
    void updateLiveControls();
    void reportError(const QString& message);
    void applyLive(bool enabled, const QString& id, bool automatic = false);
    void finishApply(const QString& path, const QJsonObject& live, QJsonObject applied, bool enabled,
        const QString& id, const QJsonObject& entry, const QByteArray& before, const QByteArray& after,
        const std::function<void(const QString&)>& fail, const QString& auditionCommit = {});
    void finishComment();
    void select(const QString& key);
    QJsonObject draft() const;
    void updateDraft(const QString& field, const QJsonValue& value);
    void change(const QJsonArray& next, bool rebuild = true, bool continuous = false);
    void step(bool forward);
    void replace(int index, const QJsonObject& node);
    void moveNode(int from, int insertion);
    void pasteNode();
    void importApo();
    void rebuildNodes();
    void vstDetails(QVBoxLayout* layout, int index, const QJsonObject& node);
    void nodeDetails(QVBoxLayout* layout, int index, int kind, const QJsonObject& node, QLabel* summary);
    QJsonObject presets() const;
    void rebuildDevicePresets();
    QString currentPreset() const;
    bool storePresets(const QJsonObject& all);
    QString newPresetName(const QString& initial = {});
    void switchPreset(const QString& name);
    void loadPreset(const QString& name);
    void updatePresetReferences(const QString& old, const QString& replacement);
    void addPresetActions(QMenu* menu);
    void savePresetFile(bool saveAs);
    QString backupDirectory() const;
    void restoreOriginal();
    void applyEditorTheme();
    void openSettings();
    void createSettingsDialog();
    void updateNodeActions();

    QJsonObject data_;
    QJsonObject aliases_;
    QString documentPath_, snapshotPath_, preferred_, key_;
    ManagerSnapshot snapshot_;
    QFileSystemWatcher watcher_;
    QJsonArray nodes_, renderedNodes_;
    QScrollArea* nodeScroll_{};
    bool managerRequestedExit_{};
    NodeHistory history_;
    bool dark_{}, writable_{}, pendingRefresh_{};
#ifdef Q_OS_WIN
    QWidget* caption_{};
    QToolButton* maximize_{};
#endif
    QWidget* workspace_{};
    QToolButton* settingsButton_{};
    QDialog* settingsDialog_{};
    QToolButton *undo_{}, *redo_{};
    QLabel *nodeCount_{}, *emptyNodes_{}, *deviceType_{};
    QListWidget *outputs_{}, *inputs_{};
    QPointer<ComparisonWindow> comparison_;
    bool comparisonOwnsConfig_{}, configurationRecoveryBlocked_{};
    QString comparisonEndpoint_, comparisonGuid_;
    QLabel *title_{}, *registration_{};
    QWidget *detailControls_{}, *presetStrip_{}, *studioButton_{};
    QString configWarning_;
    bool managerWarningPending_{};
    QComboBox* recoveryMode_{};
    LiveApplyState live_;
    QHash<QString, QToolButton*> powerButtons_;
    NodePanel* nodePanel_{};
    QComboBox* devicePresets_{};
    QPlainTextEdit* diagnostics_{};
};
}
