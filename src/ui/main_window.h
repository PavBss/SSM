#pragma once

#include "monitoring/history_buffer.h"
#include "monitoring/monitoring_engine.h"
#include "reporting/report_exporter.h"
#include "storage/session_repository.h"

#include <QMainWindow>
#include <QVector>

class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStandardItemModel;
class QTabWidget;
class QTableView;
class QTreeView;
class QSortFilterProxyModel;

namespace ssm {

class DiagnosticTableModel;
class HistoryChart;
class LiveValueLabel;
class ProcessTableModel;
class ProcessTreeModel;
class SessionTableModel;

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QString databasePath, QWidget* parent = nullptr);
    ~MainWindow() override;

private:
    void createMenus();
    [[nodiscard]] QWidget* createOverviewPage();
    [[nodiscard]] QWidget* createProcessesPage();
    [[nodiscard]] QWidget* createPerformancePage();
    [[nodiscard]] QWidget* createTimelinePage();
    [[nodiscard]] QWidget* createSessionsPage();
    [[nodiscard]] QWidget* createReportsPage();
    [[nodiscard]] QWidget* createSystemPage();
    [[nodiscard]] QWidget* createSettingsPage();

    void connectEngine();
    void updateSnapshot(SystemSnapshot snapshot);
    void updateEvents(QVector<DiagnosticEvent> events);
    void updateCurrentSession(const QString& sessionId, const QString& sessionName);
    void refreshSessions();
    void refreshEvents();
    void refreshReportSessions();
    void updateViews();
    void updateSystemInformation();
    void applyTheme(const QString& theme);
    void saveInterval(int intervalMs);
    void saveStoragePolicy();
    void startNewSession();
    void renameSelectedSession();
    void deleteSelectedSession();
    void reanalyzeSelectedSession();
    void exportSelectedSession(ReportFormat format);
    void showSelectedProcess(bool fromTree = false);
    [[nodiscard]] const SessionRecord* selectedSession() const;
    [[nodiscard]] const ProcessSnapshot* selectedProcess(bool fromTree) const;

    QString databasePath_;
    QString currentSessionId_;
    QString currentSessionName_;
    SessionRepository repository_;
    MonitoringEngine* engine_ = nullptr;
    HistoryBuffer history_;
    QVector<DiagnosticEvent> events_;
    QVector<SessionRecord> sessions_;
    SystemSnapshot latestSnapshot_;
    bool hasSnapshot_ = false;
    int snapshotsSinceRefresh_ = 0;

    QTabWidget* tabs_ = nullptr;
    QLabel* sessionStatus_ = nullptr;
    LiveValueLabel* cpuValue_ = nullptr;
    QLabel* cpuDetail_ = nullptr;
    LiveValueLabel* memoryValue_ = nullptr;
    QLabel* memoryDetail_ = nullptr;
    LiveValueLabel* gpuValue_ = nullptr;
    QLabel* gpuDetail_ = nullptr;
    LiveValueLabel* diskValue_ = nullptr;
    QLabel* diskDetail_ = nullptr;
    LiveValueLabel* networkValue_ = nullptr;
    QLabel* networkDetail_ = nullptr;
    QLabel* overviewSummary_ = nullptr;
    QLabel* systemSummary_ = nullptr;
    QPlainTextEdit* collectorErrors_ = nullptr;

    ProcessTableModel* processTableModel_ = nullptr;
    ProcessTreeModel* processTreeModel_ = nullptr;
    DiagnosticTableModel* diagnosticModel_ = nullptr;
    SessionTableModel* sessionModel_ = nullptr;
    QSortFilterProxyModel* processTableProxy_ = nullptr;
    QSortFilterProxyModel* processTreeProxy_ = nullptr;
    QTableView* processTableView_ = nullptr;
    QTreeView* processTreeView_ = nullptr;
    QTableView* eventView_ = nullptr;
    QTableView* sessionView_ = nullptr;
    QLineEdit* processSearch_ = nullptr;
    QComboBox* reportSessions_ = nullptr;
    QComboBox* themeSetting_ = nullptr;
    QSpinBox* intervalSetting_ = nullptr;
    QSpinBox* historySetting_ = nullptr;
    QSpinBox* storageSizeSetting_ = nullptr;
    QSpinBox* retentionSetting_ = nullptr;
    QStandardItemModel* processorCoreModel_ = nullptr;
    QStandardItemModel* volumeModel_ = nullptr;
    QStandardItemModel* gpuModel_ = nullptr;
    QStandardItemModel* networkModel_ = nullptr;
    HistoryChart* overviewChart_ = nullptr;
    QVector<HistoryChart*> charts_;
};

} // namespace ssm
