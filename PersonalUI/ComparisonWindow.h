#pragma once

#include "ComparisonSession.h"
#include <QMainWindow>
#include <QHash>
#include <functional>

class QCheckBox;
class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTabBar;
class QTableWidget;
class QVBoxLayout;
class ResponsePlot;

namespace ui
{
class ComparisonWindow final : public QMainWindow
{
public:
    struct Actions
    {
        std::function<QJsonObject()> presets;
        std::function<QString(const QString&, const QJsonArray&, const QJsonObject&, bool)> savePreset;
        std::function<QString(const QJsonArray&)> apply;
        std::function<bool(const QJsonObject&)> saveSettings;
    };

    ComparisonWindow(QWidget* parent, const QJsonArray& nodes, const QJsonObject& settings, Actions actions);
    void setDark(bool dark);
    bool canClose();

protected:
    void closeEvent(QCloseEvent*) override;

private:
    enum class Panel { presets, text, analysis, settings };
    enum class TableAction { undo, redo, remove, copy, paste, duplicate, up, down };
    struct Analysis
    {
        QJsonArray nodes;
        std::vector<QPointF> points;
        std::vector<double> samples;
        ResponsePeak peak;
    };
    ComparisonSlot& current();
    void updateTabs();
    void updateTable(QList<int> selection = {});
    void refreshAnalysis();
    void refreshPanels();
    void setNodes(const QJsonArray& nodes, bool gesture = false, QList<int> selection = {});
    void addFilter();
    void chooseType(int row, QPoint position);
    void advanced(int row);
    void tableAction(TableAction action);
    void reorder(const QList<int>& rows, int insertion);
    QList<int> selectedRows() const;
    void openPanel(Panel panel);
    void createPresetPanel(QVBoxLayout* layout);
    void createTextPanel(QVBoxLayout* layout);
    void createAnalysisPanel(QVBoxLayout* layout);
    void createSettingsPanel(QVBoxLayout* layout);
    void usePreset(bool add);
    void savePreset(bool saveAs);
    void renamePreset();
    bool confirmDiscard(const ComparisonSlot& slot);
    bool persistOptions();
    void apply();

    Actions actions_;
    ComparisonSession session_;
    QJsonObject savedPresets_, options_;
    QHash<QString, Analysis> analysis_;
    QHash<QString, MatchEstimate> matches_;
    QJsonArray copiedFilters_;
    QHash<int, QDialog*> panels_;
    QTabBar* tabs_{};
    QTableWidget* table_{};
    ResponsePlot* graph_{};
    QLineEdit *preamp_{}, *search_{};
    QCheckBox* preampPower_{};
    QListWidget *presetList_{}, *curveList_{};
    QPlainTextEdit *input_{}, *analysisText_{};
    QLabel *textStatus_{}, *textTarget_{};
    QComboBox* reference_{};
    bool dark_{}, updating_{};
};
}
