#pragma once

#include "ComparisonSession.h"
#include "OutputAnalysis.h"
#include "AuditionJournal.h"
#include <optional>
#include <QTimer>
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
class QSlider;
class QPushButton;
class QToolButton;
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
        std::function<void(AuditionEdit)> audition;
        std::function<QString()> restore;
    };

    ComparisonWindow(QWidget* parent, const QJsonArray& nodes, const QJsonObject& settings, Actions actions, bool powered = true, const QString& renderEndpoint = {});
    void setDark(bool dark);
    bool canClose();
    void showAtInitialGeometry();
    void auditionFinished(const QString& error);
    void stopAuditionForDeviceChange();

protected:
    void closeEvent(QCloseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
#ifdef Q_OS_WIN
    void changeEvent(QEvent*) override;
    bool nativeEvent(const QByteArray&, void*, qintptr*) override;
#endif

private:
    enum class Panel { presets, text, analysis, settings };
    enum class TableAction { undo, redo, remove, copy, paste, duplicate, up, down };
    struct Analysis
    {
        QJsonArray nodes, filters;
        double preamp{}, maxGain{};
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
    void renamePreset(const QString& id);
    void duplicatePreset(const QString& id);
    void removePreset(QString id);
    void holdAudition();
    QPushButton* resume_{};
    bool held_{};
    void setPreamp(double gain, bool gesture);
    void configureAnalysis();
    void pollAnalysis();
    void selectFilter(int row);
    void editParameter(int row, int column, double value, bool gesture);
    void updateStudioControls();
#ifdef Q_OS_WIN
    void toggleMaximize();
    void updateMaximizeButton();
#endif
    bool confirmDiscard(const ComparisonSlot& slot);
    bool persistOptions();
    void apply();
    void requestAudition();
    AuditionEdit currentAudition() const;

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
    QSlider* preampSlider_{};
    QWidget* caption_{};
    QToolButton* maximize_{};
    QPushButton *commit_{}, *addFilterButton_{};
    QToolButton *undoButton_{}, *redoButton_{}, *duplicateButton_{}, *removeFilterButton_{}, *detailFilterButton_{};
    QLabel* rateBadge_{};
    QLabel* captureStatus_{};
    QLabel* auditionStatus_{};
    std::optional<AuditionEdit> requested_;
    class OutputMeterWidget* outputMeter_{};
    QString renderEndpoint_;
    OutputAnalysis output_;
    QTimer outputTimer_;
    QTimer responseTimer_;
    QListWidget *presetList_{}, *curveList_{};
    QPlainTextEdit *input_{}, *analysisText_{};
    QLabel *textStatus_{}, *textTarget_{};
    QComboBox* reference_{};
    int analysisRate_{48000};
    std::uint64_t outputSequence_{};
    bool rateMeasured_{};
    bool dark_{}, updating_{};
};
}
