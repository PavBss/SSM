#include "main_window.h"

#include "diagnostics/diagnostic_engine.h"
#include "ui/event_session_models.h"
#include "ui/history_chart.h"
#include "ui/live_value_label.h"
#include "ui/process_table_model.h"
#include "ui/process_tree_model.h"

#include <QAction>
#include <QApplication>
#include <QHash>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTreeView>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QSortFilterProxyModel>
#include <QSysInfo>
#include <QStyleFactory>
#include <QTextBrowser>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ssm {
namespace {

int settingInt(const QString& key, int fallback) {
    bool ok = false;
    const int value = QSettings().value(key, fallback).toInt(&ok);
    return ok ? value : fallback;
}

QString formatBytes(const std::optional<std::uint64_t>& value) {
    if (!value.has_value()) {
        return QStringLiteral("N/A");
    }
    static const QStringList units{QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"),
                                   QStringLiteral("GiB"), QStringLiteral("TiB")};
    double amount = static_cast<double>(*value);
    int unit = 0;
    while (amount >= 1024.0 && unit < units.size() - 1) {
        amount /= 1024.0;
        ++unit;
    }
    return QStringLiteral("%1 %2").arg(amount, 0, 'f', unit == 0 ? 0 : 1).arg(units[unit]);
}

QString formatRate(const std::optional<double>& value) {
    if (!value.has_value() || !std::isfinite(*value)) {
        return QStringLiteral("N/A");
    }
    return formatBytes(static_cast<std::uint64_t>(std::max(0.0, *value))) + QStringLiteral("/s");
}

QString formatPercent(const std::optional<double>& value) {
    return value.has_value() && std::isfinite(*value)
        ? QStringLiteral("%1%").arg(*value, 0, 'f', 1) : QStringLiteral("N/A");
}

QFrame* metricCard(const QString& title, LiveValueLabel*& value, QLabel*& detail) {
    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("metricCard"));
    frame->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(14, 12, 14, 12);
    auto* titleLabel = new QLabel(title, frame);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 0.9);
    titleLabel->setFont(titleFont);
    value = new LiveValueLabel(frame);
    value->setLiveText(QStringLiteral("N/A"));
    QFont valueFont = value->font();
    valueFont.setPointSize(21);
    valueFont.setBold(true);
    value->setFont(valueFont);
    detail = new QLabel(QStringLiteral("Waiting for a sample"), frame);
    detail->setWordWrap(true);
    layout->addWidget(titleLabel);
    layout->addWidget(value);
    layout->addWidget(detail);
    return frame;
}

void configureTable(QTableView* view) {
    view->setAlternatingRowColors(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setSortingEnabled(true);
    view->verticalHeader()->hide();
    view->horizontalHeader()->setStretchLastSection(true);
}

} // namespace

MainWindow::MainWindow(QString databasePath, QWidget* parent)
    : QMainWindow(parent), databasePath_(std::move(databasePath)),
      history_(static_cast<std::size_t>(std::clamp(settingInt(QStringLiteral("history/points"), 600), 60, 3600))) {
    setWindowTitle(QStringLiteral("Syntropic System Monitor"));
    setMinimumSize(980, 680);
    resize(1440, 900);
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    tabs_ = new QTabWidget(this);
    tabs_->addTab(createOverviewPage(), QStringLiteral("Overview"));
    tabs_->addTab(createProcessesPage(), QStringLiteral("Processes"));
    tabs_->addTab(createPerformancePage(), QStringLiteral("Performance"));
    tabs_->addTab(createTimelinePage(), QStringLiteral("Timeline"));
    tabs_->addTab(createSessionsPage(), QStringLiteral("Sessions"));
    tabs_->addTab(createReportsPage(), QStringLiteral("Reports"));
    tabs_->addTab(createSystemPage(), QStringLiteral("System"));
    tabs_->addTab(createSettingsPage(), QStringLiteral("Settings"));
    setCentralWidget(tabs_);
    createMenus();

    const int intervalMs = std::clamp(settingInt(QStringLiteral("monitoring/intervalMs"), 1000), 500, 5000);
    const int maximumSizeMiB = std::clamp(settingInt(QStringLiteral("storage/maximumSizeMiB"), 512), 16, 4096);
    const int retentionDays = std::clamp(settingInt(QStringLiteral("storage/retentionDays"), 30), 1, 3650);
    QString storageError;
    if (!repository_.open(databasePath_, static_cast<std::uint64_t>(maximumSizeMiB), retentionDays, &storageError)) {
        statusBar()->showMessage(QStringLiteral("History database unavailable: %1").arg(storageError), 30'000);
    }

    engine_ = new MonitoringEngine(databasePath_, intervalMs,
                                   static_cast<std::uint64_t>(maximumSizeMiB), retentionDays, this);
    connectEngine();
    refreshSessions();
    applyTheme(QSettings().value(QStringLiteral("appearance/theme"), QStringLiteral("Light")).toString());
    engine_->start();
}

MainWindow::~MainWindow() {
    if (engine_ != nullptr) {
        delete engine_;
        engine_ = nullptr;
    }
    repository_.close();
}

void MainWindow::createMenus() {
    QMenu* fileMenu = menuBar()->addMenu(QStringLiteral("File"));
    QAction* newSessionAction = fileMenu->addAction(QStringLiteral("New diagnostic session…"));
    connect(newSessionAction, &QAction::triggered, this, [this] { startNewSession(); });
    fileMenu->addSeparator();
    QAction* exitAction = fileMenu->addAction(QStringLiteral("Exit"));
    connect(exitAction, &QAction::triggered, this, &QWidget::close);

    QMenu* viewMenu = menuBar()->addMenu(QStringLiteral("View"));
    QAction* lightAction = viewMenu->addAction(QStringLiteral("Light mode"));
    QAction* darkAction = viewMenu->addAction(QStringLiteral("Dark mode"));
    connect(lightAction, &QAction::triggered, this, [this] {
        if (themeSetting_ != nullptr) themeSetting_->setCurrentText(QStringLiteral("Light"));
        applyTheme(QStringLiteral("Light"));
    });
    connect(darkAction, &QAction::triggered, this, [this] {
        if (themeSetting_ != nullptr) themeSetting_->setCurrentText(QStringLiteral("Dark"));
        applyTheme(QStringLiteral("Dark"));
    });

    QMenu* helpMenu = menuBar()->addMenu(QStringLiteral("Help"));
    QAction* aboutAction = helpMenu->addAction(QStringLiteral("About SSM"));
    connect(aboutAction, &QAction::triggered, this, [this] {
        QMessageBox::about(this, QStringLiteral("About SSM"),
                           QStringLiteral("Syntropic System Monitor 0.1.0\n"
                                          "Windows performance monitoring and diagnostic session recording."));
    });
}

QWidget* MainWindow::createOverviewPage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* titleRow = new QHBoxLayout;
    auto* title = new QLabel(QStringLiteral("Live system overview"), page);
    QFont titleFont = title->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    title->setFont(titleFont);
    sessionStatus_ = new QLabel(QStringLiteral("Starting monitor…"), page);
    sessionStatus_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    titleRow->addWidget(title);
    titleRow->addStretch(1);
    titleRow->addWidget(sessionStatus_);
    layout->addLayout(titleRow);

    auto* cards = new QGridLayout;
    cards->setSpacing(10);
    cards->addWidget(metricCard(QStringLiteral("CPU"), cpuValue_, cpuDetail_), 0, 0);
    cards->addWidget(metricCard(QStringLiteral("Memory"), memoryValue_, memoryDetail_), 0, 1);
    cards->addWidget(metricCard(QStringLiteral("GPU"), gpuValue_, gpuDetail_), 0, 2);
    cards->addWidget(metricCard(QStringLiteral("Disk"), diskValue_, diskDetail_), 0, 3);
    cards->addWidget(metricCard(QStringLiteral("Network"), networkValue_, networkDetail_), 0, 4);
    for (int column = 0; column < 5; ++column) {
        cards->setColumnStretch(column, 1);
    }
    layout->addLayout(cards);

    overviewChart_ = new HistoryChart(HistoryMetric::Cpu, page);
    layout->addWidget(overviewChart_, 1);
    overviewSummary_ = new QLabel(QStringLiteral("System information will appear after the first sample."), page);
    overviewSummary_->setWordWrap(true);
    layout->addWidget(overviewSummary_);
    collectorErrors_ = new QPlainTextEdit(page);
    collectorErrors_->setReadOnly(true);
    collectorErrors_->setMaximumHeight(76);
    collectorErrors_->setPlaceholderText(QStringLiteral("No collector errors in the latest sample."));
    layout->addWidget(collectorErrors_);
    return page;
}

QWidget* MainWindow::createProcessesPage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* toolbar = new QHBoxLayout;
    processSearch_ = new QLineEdit(page);
    processSearch_->setPlaceholderText(QStringLiteral("Search process name, PID or path"));
    toolbar->addWidget(processSearch_, 1);
    auto* detailsButton = new QPushButton(QStringLiteral("Details"), page);
    toolbar->addWidget(detailsButton);
    layout->addLayout(toolbar);

    processTableModel_ = new ProcessTableModel(this);
    processTreeModel_ = new ProcessTreeModel(this);
    processTableProxy_ = new QSortFilterProxyModel(this);
    processTableProxy_->setSourceModel(processTableModel_);
    processTableProxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    processTableProxy_->setFilterKeyColumn(-1);
    processTableProxy_->setSortRole(Qt::UserRole);
    processTableProxy_->setDynamicSortFilter(true);
    processTreeProxy_ = new QSortFilterProxyModel(this);
    processTreeProxy_->setSourceModel(processTreeModel_);
    processTreeProxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    processTreeProxy_->setFilterKeyColumn(-1);
    processTreeProxy_->setRecursiveFilteringEnabled(true);
    processTreeProxy_->setSortRole(Qt::UserRole);
    processTreeProxy_->setDynamicSortFilter(true);

    auto* views = new QTabWidget(page);
    processTableView_ = new QTableView(views);
    processTableView_->setModel(processTableProxy_);
    configureTable(processTableView_);
    processTableView_->sortByColumn(ProcessTableModel::Cpu, Qt::DescendingOrder);
    processTableView_->horizontalHeader()->setSectionResizeMode(ProcessTableModel::Path, QHeaderView::Stretch);
    processTableView_->horizontalHeader()->setSectionResizeMode(ProcessTableModel::Name, QHeaderView::ResizeToContents);
    views->addTab(processTableView_, QStringLiteral("List"));

    processTreeView_ = new QTreeView(views);
    processTreeView_->setModel(processTreeProxy_);
    processTreeView_->setAlternatingRowColors(true);
    processTreeView_->setSortingEnabled(true);
    processTreeView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    processTreeView_->setSelectionMode(QAbstractItemView::SingleSelection);
    processTreeView_->header()->setStretchLastSection(true);
    processTreeView_->header()->setSectionResizeMode(4, QHeaderView::Stretch);
    views->addTab(processTreeView_, QStringLiteral("Tree"));
    layout->addWidget(views, 1);

    connect(processSearch_, &QLineEdit::textChanged, this, [this](const QString& text) {
        processTableProxy_->setFilterFixedString(text);
        processTreeProxy_->setFilterFixedString(text);
    });
    connect(detailsButton, &QPushButton::clicked, this, [this, views] {
        showSelectedProcess(views->currentIndex() == 1);
    });
    connect(processTableView_, &QTableView::doubleClicked, this, [this] { showSelectedProcess(false); });
    connect(processTreeView_, &QTreeView::doubleClicked, this, [this] { showSelectedProcess(true); });
    return page;
}

QWidget* MainWindow::createPerformancePage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* views = new QTabWidget(page);

    auto* cpuPage = new QWidget(views);
    auto* cpuLayout = new QHBoxLayout(cpuPage);
    auto* cpuChart = new HistoryChart(HistoryMetric::Cpu, cpuPage);
    charts_.push_back(cpuChart);
    cpuLayout->addWidget(cpuChart, 1);
    processorCoreModel_ = new QStandardItemModel(0, 2, this);
    processorCoreModel_->setHorizontalHeaderLabels({QStringLiteral("Logical CPU"), QStringLiteral("Load")});
    auto* coreView = new QTableView(cpuPage);
    coreView->setModel(processorCoreModel_);
    coreView->verticalHeader()->hide();
    coreView->horizontalHeader()->setStretchLastSection(true);
    coreView->setMaximumWidth(245);
    cpuLayout->addWidget(coreView);
    views->addTab(cpuPage, QStringLiteral("CPU"));

    const QVector<QPair<HistoryMetric, QString>> metrics{
        {HistoryMetric::Memory, QStringLiteral("Memory")},
        {HistoryMetric::Gpu, QStringLiteral("GPU")},
        {HistoryMetric::Disk, QStringLiteral("Disk")},
        {HistoryMetric::Network, QStringLiteral("Network")}};
    for (const auto& metric : metrics) {
        auto* chart = new HistoryChart(metric.first, views);
        charts_.push_back(chart);
        views->addTab(chart, metric.second);
    }
    layout->addWidget(views, 1);
    auto* note = new QLabel(QStringLiteral(
        "GPU chart shows the busiest reported engine. Unavailable counters remain N/A."), page);
    note->setWordWrap(true);
    layout->addWidget(note);
    return page;
}

QWidget* MainWindow::createTimelinePage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* chart = new HistoryChart(HistoryMetric::Cpu, page);
    charts_.push_back(chart);
    layout->addWidget(chart);
    diagnosticModel_ = new DiagnosticTableModel(this);
    eventView_ = new QTableView(page);
    eventView_->setModel(diagnosticModel_);
    configureTable(eventView_);
    eventView_->setWordWrap(true);
    eventView_->setMinimumHeight(190);
    layout->addWidget(eventView_, 1);
    return page;
}

QWidget* MainWindow::createSessionsPage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* toolbar = new QHBoxLayout;
    const auto addButton = [this, page, toolbar](const QString& text, auto action) {
        auto* button = new QPushButton(text, page);
        toolbar->addWidget(button);
        connect(button, &QPushButton::clicked, this, action);
    };
    addButton(QStringLiteral("New session"), &MainWindow::startNewSession);
    addButton(QStringLiteral("Rename"), &MainWindow::renameSelectedSession);
    addButton(QStringLiteral("Delete"), &MainWindow::deleteSelectedSession);
    addButton(QStringLiteral("Re-analyze"), &MainWindow::reanalyzeSelectedSession);
    addButton(QStringLiteral("Refresh"), &MainWindow::refreshSessions);
    toolbar->addStretch(1);
    layout->addLayout(toolbar);
    sessionModel_ = new SessionTableModel(this);
    sessionView_ = new QTableView(page);
    sessionView_->setModel(sessionModel_);
    configureTable(sessionView_);
    sessionView_->setSortingEnabled(false);
    sessionView_->horizontalHeader()->setSectionResizeMode(SessionTableModel::Name, QHeaderView::Stretch);
    layout->addWidget(sessionView_, 1);
    return page;
}

QWidget* MainWindow::createReportsPage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* title = new QLabel(QStringLiteral("Export a saved diagnostic session"), page);
    QFont font = title->font();
    font.setPointSize(15);
    font.setBold(true);
    title->setFont(font);
    layout->addWidget(title);
    reportSessions_ = new QComboBox(page);
    layout->addWidget(reportSessions_);

    auto* buttons = new QHBoxLayout;
    const QVector<QPair<QString, ReportFormat>> formats{
        {QStringLiteral("Export JSON"), ReportFormat::Json},
        {QStringLiteral("Export CSV"), ReportFormat::Csv},
        {QStringLiteral("Export HTML"), ReportFormat::Html}};
    for (const auto& format : formats) {
        auto* button = new QPushButton(format.first, page);
        buttons->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, format] { exportSelectedSession(format.second); });
    }
    buttons->addStretch(1);
    layout->addLayout(buttons);
    auto* explanation = new QLabel(QStringLiteral(
        "Reports include recorded samples and diagnostic events. Missing readings are exported as N/A or null."
        " Diagnostic patterns are observations and do not prove a cause."), page);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    layout->addStretch(1);
    return page;
}

QWidget* MainWindow::createSystemPage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    systemSummary_ = new QLabel(QStringLiteral("System details will appear after the first sample."), page);
    systemSummary_->setWordWrap(true);
    layout->addWidget(systemSummary_);

    volumeModel_ = new QStandardItemModel(0, 3, this);
    volumeModel_->setHorizontalHeaderLabels({QStringLiteral("Volume"), QStringLiteral("Total"), QStringLiteral("Free")});
    gpuModel_ = new QStandardItemModel(0, 5, this);
    gpuModel_->setHorizontalHeaderLabels({QStringLiteral("Adapter"), QStringLiteral("Dedicated capacity"),
                                          QStringLiteral("Shared capacity"), QStringLiteral("App dedicated"),
                                          QStringLiteral("App shared")});
    networkModel_ = new QStandardItemModel(0, 4, this);
    networkModel_->setHorizontalHeaderLabels({QStringLiteral("Interface"), QStringLiteral("Status"),
                                               QStringLiteral("Receive"), QStringLiteral("Send")});

    auto* views = new QTabWidget(page);
    auto* volumes = new QTableView(views);
    volumes->setModel(volumeModel_);
    configureTable(volumes);
    views->addTab(volumes, QStringLiteral("Volumes"));
    auto* gpu = new QTableView(views);
    gpu->setModel(gpuModel_);
    configureTable(gpu);
    views->addTab(gpu, QStringLiteral("GPU adapters"));
    auto* network = new QTableView(views);
    network->setModel(networkModel_);
    configureTable(network);
    views->addTab(network, QStringLiteral("Network interfaces"));
    layout->addWidget(views, 1);
    return page;
}

QWidget* MainWindow::createSettingsPage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* form = new QFormLayout;
    intervalSetting_ = new QSpinBox(page);
    intervalSetting_->setRange(500, 5000);
    intervalSetting_->setSingleStep(500);
    intervalSetting_->setSuffix(QStringLiteral(" ms"));
    intervalSetting_->setValue(std::clamp(settingInt(QStringLiteral("monitoring/intervalMs"), 1000), 500, 5000));
    form->addRow(QStringLiteral("Collection interval"), intervalSetting_);

    historySetting_ = new QSpinBox(page);
    historySetting_->setRange(60, 3600);
    historySetting_->setSingleStep(60);
    historySetting_->setSuffix(QStringLiteral(" points"));
    historySetting_->setValue(std::clamp(settingInt(QStringLiteral("history/points"), 600), 60, 3600));
    form->addRow(QStringLiteral("In-memory chart history"), historySetting_);

    storageSizeSetting_ = new QSpinBox(page);
    storageSizeSetting_->setRange(16, 4096);
    storageSizeSetting_->setSingleStep(64);
    storageSizeSetting_->setSuffix(QStringLiteral(" MiB"));
    storageSizeSetting_->setValue(std::clamp(settingInt(QStringLiteral("storage/maximumSizeMiB"), 512), 16, 4096));
    form->addRow(QStringLiteral("Maximum database size"), storageSizeSetting_);

    retentionSetting_ = new QSpinBox(page);
    retentionSetting_->setRange(1, 3650);
    retentionSetting_->setSuffix(QStringLiteral(" days"));
    retentionSetting_->setValue(std::clamp(settingInt(QStringLiteral("storage/retentionDays"), 30), 1, 3650));
    form->addRow(QStringLiteral("Session retention"), retentionSetting_);

    themeSetting_ = new QComboBox(page);
    themeSetting_->addItems({QStringLiteral("Light"), QStringLiteral("Dark")});
    themeSetting_->setCurrentText(QSettings().value(QStringLiteral("appearance/theme"), QStringLiteral("Light")).toString());
    form->addRow(QStringLiteral("Theme"), themeSetting_);
    layout->addLayout(form);

    auto* note = new QLabel(QStringLiteral(
        "Settings apply immediately. Collection remains in the monitoring thread. The database is stored at:\n%1")
            .arg(databasePath_), page);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);

    connect(intervalSetting_, &QSpinBox::valueChanged, this, [this](int value) { saveInterval(value); });
    connect(historySetting_, &QSpinBox::valueChanged, this, [this](int value) {
        history_.setCapacity(static_cast<std::size_t>(value));
        QSettings().setValue(QStringLiteral("history/points"), value);
        updateViews();
    });
    connect(storageSizeSetting_, &QSpinBox::valueChanged, this, [this] { saveStoragePolicy(); });
    connect(retentionSetting_, &QSpinBox::valueChanged, this, [this] { saveStoragePolicy(); });
    connect(themeSetting_, &QComboBox::currentTextChanged, this, [this](const QString& theme) {
        QSettings().setValue(QStringLiteral("appearance/theme"), theme);
        applyTheme(theme);
    });
    return page;
}

void MainWindow::connectEngine() {
    connect(engine_, &MonitoringEngine::snapshotReady, this,
            [this](SystemSnapshot snapshot) { updateSnapshot(std::move(snapshot)); });
    connect(engine_, &MonitoringEngine::diagnosticEventsReady, this,
            [this](QVector<DiagnosticEvent> events) { updateEvents(std::move(events)); });
    connect(engine_, &MonitoringEngine::sessionChanged, this,
            [this](const QString& id, const QString& name) { updateCurrentSession(id, name); });
    connect(engine_, &MonitoringEngine::recordingChanged, this, [this](bool recording) {
        if (recording && !currentSessionName_.isEmpty()) {
            sessionStatus_->setText(QStringLiteral("Recording: %1").arg(currentSessionName_));
        } else if (currentSessionId_.isEmpty()) {
            sessionStatus_->setText(QStringLiteral("Recording stopped"));
        }
    });
    connect(engine_, &MonitoringEngine::errorOccurred, this, [this](const QString& message) {
        statusBar()->showMessage(message, 20'000);
    });
}

void MainWindow::updateSnapshot(SystemSnapshot snapshot) {
    if (!snapshot.timestamp.isValid()) {
        statusBar()->showMessage(QStringLiteral("Collector returned a sample without a valid timestamp."), 15'000);
        return;
    }
    latestSnapshot_ = std::move(snapshot);
    hasSnapshot_ = true;
    history_.append(latestSnapshot_);
    processTableModel_->setProcesses(latestSnapshot_.processes);
    processTreeModel_->setProcesses(latestSnapshot_.processes);
    updateViews();
    updateSystemInformation();

    if (collectorErrors_ != nullptr) {
        collectorErrors_->setPlainText(latestSnapshot_.collectorErrors.join(QLatin1Char('\n')));
    }
    ++snapshotsSinceRefresh_;
    if (snapshotsSinceRefresh_ >= 10) {
        snapshotsSinceRefresh_ = 0;
        refreshSessions();
    }
}

void MainWindow::updateEvents(QVector<DiagnosticEvent> events) {
    for (DiagnosticEvent& event : events) {
        bool replaced = false;
        for (DiagnosticEvent& existing : events_) {
            if (existing.id == event.id) {
                existing = std::move(event);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            events_.push_back(std::move(event));
        }
    }
    diagnosticModel_->setEvents(events_);
}

void MainWindow::updateCurrentSession(const QString& sessionId, const QString& sessionName) {
    currentSessionId_ = sessionId;
    currentSessionName_ = sessionName;
    if (sessionId.isEmpty()) {
        sessionStatus_->setText(QStringLiteral("Recording stopped"));
        events_.clear();
        diagnosticModel_->setEvents(events_);
    } else {
        sessionStatus_->setText(QStringLiteral("Recording: %1").arg(sessionName));
        refreshEvents();
    }
    refreshSessions();
}

void MainWindow::refreshSessions() {
    if (!repository_.isOpen()) {
        return;
    }
    QString error;
    sessions_ = repository_.listSessions(&error);
    if (!error.isEmpty()) {
        statusBar()->showMessage(error, 20'000);
        return;
    }
    sessionModel_->setSessions(sessions_);
    refreshReportSessions();
}

void MainWindow::refreshEvents() {
    if (!repository_.isOpen() || currentSessionId_.isEmpty()) {
        return;
    }
    QString error;
    const QVector<DiagnosticEvent> loaded = repository_.readEvents(currentSessionId_, &error);
    if (!error.isEmpty()) {
        statusBar()->showMessage(error, 20'000);
        return;
    }
    events_ = loaded;
    diagnosticModel_->setEvents(events_);
}

void MainWindow::refreshReportSessions() {
    if (reportSessions_ == nullptr) {
        return;
    }
    const QString selectedId = reportSessions_->currentData().toString();
    reportSessions_->clear();
    for (const SessionRecord& session : sessions_) {
        const QString label = QStringLiteral("%1 — %2")
                                  .arg(session.name, session.startedAt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
        reportSessions_->addItem(label, session.id);
    }
    const int selectedIndex = reportSessions_->findData(selectedId);
    if (selectedIndex >= 0) {
        reportSessions_->setCurrentIndex(selectedIndex);
    }
}

void MainWindow::updateViews() {
    if (!hasSnapshot_) {
        return;
    }
    const SystemSnapshot& snapshot = latestSnapshot_;
    const auto& memory = snapshot.memory;
    cpuValue_->setLiveText(formatPercent(snapshot.cpuPercent));
    cpuDetail_->setText(snapshot.processor.model.isEmpty()
                            ? QStringLiteral("Processor information unavailable")
                            : snapshot.processor.model);

    if (memory.usedBytes.has_value() && memory.totalBytes.has_value()) {
        memoryValue_->setLiveText(QStringLiteral("%1 / %2")
                                  .arg(formatBytes(memory.usedBytes), formatBytes(memory.totalBytes)));
        memoryDetail_->setText(QStringLiteral("%1 available · commit %2 / %3")
                                   .arg(formatBytes(memory.availableBytes), formatBytes(memory.commitBytes),
                                        formatBytes(memory.commitLimitBytes)));
    } else {
        memoryValue_->setLiveText(QStringLiteral("N/A"));
        memoryDetail_->setText(QStringLiteral("Physical memory counters unavailable"));
    }

    std::optional<double> peakGpu;
    for (const GpuEngineSnapshot& engine : snapshot.gpu.engines) {
        if (engine.utilizationPercent.has_value() &&
            (!peakGpu.has_value() || *engine.utilizationPercent > *peakGpu)) {
            peakGpu = engine.utilizationPercent;
        }
    }
    gpuValue_->setLiveText(formatPercent(peakGpu));
    gpuDetail_->setText(QStringLiteral("Dedicated %1 · shared %2")
                            .arg(formatBytes(snapshot.gpu.dedicatedBytes), formatBytes(snapshot.gpu.sharedBytes)));

    if (snapshot.disk.readBytesPerSecond.has_value() || snapshot.disk.writeBytesPerSecond.has_value()) {
        diskValue_->setLiveText(QStringLiteral("R %1 · W %2")
                                .arg(formatRate(snapshot.disk.readBytesPerSecond),
                                     formatRate(snapshot.disk.writeBytesPerSecond)));
    } else {
        diskValue_->setLiveText(QStringLiteral("N/A"));
    }
    diskDetail_->setText(QStringLiteral("Active time %1 · %2 volume(s)")
                             .arg(formatPercent(snapshot.disk.activePercent))
                             .arg(snapshot.disk.volumes.size()));

    double receive = 0.0;
    double send = 0.0;
    bool networkAvailable = !snapshot.networkInterfaces.empty();
    bool networkComplete = true;
    bool anyOperational = false;
    for (const NetworkInterfaceSnapshot& interface : snapshot.networkInterfaces) {
        if (!interface.operational) {
            continue;
        }
        anyOperational = true;
        if (!interface.receiveBytesPerSecond.has_value() || !interface.sendBytesPerSecond.has_value()) {
            networkComplete = false;
        } else {
            receive += *interface.receiveBytesPerSecond;
            send += *interface.sendBytesPerSecond;
        }
    }
    if (networkAvailable && networkComplete) {
        if (!anyOperational) {
            receive = 0.0;
            send = 0.0;
        }
        networkValue_->setLiveText(QStringLiteral("↓ %1 · ↑ %2").arg(formatRate(receive), formatRate(send)));
        networkDetail_->setText(QStringLiteral("%1 interface(s)").arg(snapshot.networkInterfaces.size()));
    } else {
        networkValue_->setLiveText(QStringLiteral("N/A"));
        networkDetail_->setText(QStringLiteral("Interface rate counters unavailable"));
    }

    const QString processor = snapshot.processor.model.isEmpty()
        ? QStringLiteral("N/A") : snapshot.processor.model;
    const QString overview = QStringLiteral("%1 · %2 · %3 core(s), %4 logical processor(s) · %5")
        .arg(processor, snapshot.processor.architecture.isEmpty() ? QStringLiteral("N/A") : snapshot.processor.architecture)
        .arg(snapshot.processor.coreCount)
        .arg(snapshot.processor.logicalProcessorCount)
        .arg(QSysInfo::prettyProductName());
    if (overviewSummary_ != nullptr) {
        overviewSummary_->setText(overview);
    }

    const auto points = history_.points();
    if (overviewChart_ != nullptr) {
        overviewChart_->setPoints(points);
    }
    for (HistoryChart* chart : charts_) {
        chart->setPoints(points);
    }

    if (processorCoreModel_ != nullptr) {
        processorCoreModel_->removeRows(0, processorCoreModel_->rowCount());
        for (std::size_t i = 0; i < snapshot.perLogicalCpuPercent.size(); ++i) {
            QList<QStandardItem*> row;
            row.append(new QStandardItem(QStringLiteral("CPU %1").arg(i)));
            row.append(new QStandardItem(formatPercent(snapshot.perLogicalCpuPercent[i])));
            processorCoreModel_->appendRow(row);
        }
    }
}

void MainWindow::updateSystemInformation() {
    if (!hasSnapshot_ || systemSummary_ == nullptr) {
        return;
    }
    const SystemSnapshot& snapshot = latestSnapshot_;
    systemSummary_->setText(QStringLiteral(
        "Processor: %1\nArchitecture: %2\nPhysical cores: %3 · Logical processors: %4\n"
        "Windows: %5 · Kernel: %6\nPhysical memory: %7 total · %8 used · %9 available\n"
        "Commit charge: %10 / %11 · Kernel paged pool: %12 · Non-paged pool: %13")
        .arg(snapshot.processor.model.isEmpty() ? QStringLiteral("N/A") : snapshot.processor.model,
             snapshot.processor.architecture.isEmpty() ? QStringLiteral("N/A") : snapshot.processor.architecture)
        .arg(snapshot.processor.coreCount)
        .arg(snapshot.processor.logicalProcessorCount)
        .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion())
        .arg(formatBytes(snapshot.memory.totalBytes), formatBytes(snapshot.memory.usedBytes),
             formatBytes(snapshot.memory.availableBytes), formatBytes(snapshot.memory.commitBytes),
             formatBytes(snapshot.memory.commitLimitBytes), formatBytes(snapshot.memory.kernelPagedBytes),
             formatBytes(snapshot.memory.kernelNonPagedBytes)));

    volumeModel_->removeRows(0, volumeModel_->rowCount());
    for (const VolumeSnapshot& volume : snapshot.disk.volumes) {
        volumeModel_->appendRow({new QStandardItem(volume.name),
                                 new QStandardItem(formatBytes(volume.totalBytes)),
                                 new QStandardItem(formatBytes(volume.freeBytes))});
    }
    gpuModel_->removeRows(0, gpuModel_->rowCount());
    for (const GpuAdapterSnapshot& adapter : snapshot.gpu.adapters) {
        gpuModel_->appendRow({new QStandardItem(adapter.name),
                              new QStandardItem(formatBytes(adapter.dedicatedTotalBytes)),
                              new QStandardItem(formatBytes(adapter.sharedTotalBytes)),
                              new QStandardItem(formatBytes(adapter.currentProcessDedicatedBytes)),
                              new QStandardItem(formatBytes(adapter.currentProcessSharedBytes))});
    }
    networkModel_->removeRows(0, networkModel_->rowCount());
    for (const NetworkInterfaceSnapshot& interface : snapshot.networkInterfaces) {
        networkModel_->appendRow({new QStandardItem(interface.name),
                                  new QStandardItem(interface.operational ? QStringLiteral("Up") : QStringLiteral("Down")),
                                  new QStandardItem(formatRate(interface.receiveBytesPerSecond)),
                                  new QStandardItem(formatRate(interface.sendBytesPerSecond))});
    }
}

void MainWindow::applyTheme(const QString& theme) {
    if (theme.compare(QStringLiteral("Dark"), Qt::CaseInsensitive) != 0) {
        qApp->setPalette(QApplication::style()->standardPalette());
        return;
    }
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(32, 35, 40));
    palette.setColor(QPalette::WindowText, QColor(230, 233, 238));
    palette.setColor(QPalette::Base, QColor(24, 27, 31));
    palette.setColor(QPalette::AlternateBase, QColor(38, 42, 48));
    palette.setColor(QPalette::ToolTipBase, QColor(40, 44, 50));
    palette.setColor(QPalette::ToolTipText, QColor(235, 238, 242));
    palette.setColor(QPalette::Text, QColor(230, 233, 238));
    palette.setColor(QPalette::Button, QColor(48, 53, 60));
    palette.setColor(QPalette::ButtonText, QColor(230, 233, 238));
    palette.setColor(QPalette::BrightText, QColor(255, 90, 90));
    palette.setColor(QPalette::Link, QColor(93, 171, 238));
    palette.setColor(QPalette::Highlight, QColor(39, 139, 210));
    palette.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
    palette.setColor(QPalette::Mid, QColor(76, 82, 91));
    palette.setColor(QPalette::PlaceholderText, QColor(145, 151, 160));
    qApp->setPalette(palette);
}

void MainWindow::saveInterval(int intervalMs) {
    QSettings().setValue(QStringLiteral("monitoring/intervalMs"), intervalMs);
    if (engine_ != nullptr) {
        engine_->setInterval(intervalMs);
    }
}

void MainWindow::saveStoragePolicy() {
    const int maximumSizeMiB = storageSizeSetting_->value();
    const int retentionDays = retentionSetting_->value();
    QSettings settings;
    settings.setValue(QStringLiteral("storage/maximumSizeMiB"), maximumSizeMiB);
    settings.setValue(QStringLiteral("storage/retentionDays"), retentionDays);
    if (engine_ != nullptr) {
        engine_->setStoragePolicy(maximumSizeMiB, retentionDays);
    }
}

void MainWindow::startNewSession() {
    bool accepted = false;
    const QString name = QInputDialog::getText(
        this, QStringLiteral("New diagnostic session"), QStringLiteral("Session name:"),
        QLineEdit::Normal, QStringLiteral("Diagnostic session"), &accepted);
    if (accepted && !name.trimmed().isEmpty() && engine_ != nullptr) {
        engine_->startNewSession(name.trimmed());
    }
}

const SessionRecord* MainWindow::selectedSession() const {
    if (sessionView_ == nullptr || !sessionView_->currentIndex().isValid()) {
        return nullptr;
    }
    return sessionModel_->sessionAt(sessionView_->currentIndex().row());
}

void MainWindow::renameSelectedSession() {
    const SessionRecord* session = selectedSession();
    if (session == nullptr) {
        statusBar()->showMessage(QStringLiteral("Select a session first."), 5000);
        return;
    }
    bool accepted = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Rename session"),
                                               QStringLiteral("Session name:"), QLineEdit::Normal,
                                               session->name, &accepted);
    if (!accepted || name.trimmed().isEmpty()) {
        return;
    }
    QString error;
    if (!repository_.renameSession(session->id, name.trimmed(), &error)) {
        QMessageBox::warning(this, QStringLiteral("Rename failed"), error);
        return;
    }
    refreshSessions();
}

void MainWindow::deleteSelectedSession() {
    const SessionRecord* session = selectedSession();
    if (session == nullptr) {
        statusBar()->showMessage(QStringLiteral("Select a saved session first."), 5000);
        return;
    }
    if (!session->endedAt.has_value()) {
        QMessageBox::information(this, QStringLiteral("Session is recording"),
                                 QStringLiteral("Stop or finish the active session before deleting it."));
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("Delete session"),
                              QStringLiteral("Delete '%1' and its recorded data?").arg(session->name)) !=
        QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!repository_.deleteSession(session->id, &error)) {
        QMessageBox::warning(this, QStringLiteral("Delete failed"), error);
        return;
    }
    refreshSessions();
}

void MainWindow::reanalyzeSelectedSession() {
    const SessionRecord* session = selectedSession();
    if (session == nullptr) {
        statusBar()->showMessage(QStringLiteral("Select a session first."), 5000);
        return;
    }
    if (!session->endedAt.has_value()) {
        QMessageBox::information(this, QStringLiteral("Session is recording"),
                                 QStringLiteral("Re-analysis is available after the session is saved."));
        return;
    }
    const QString sessionId = session->id;
    QString error;
    const QVector<SystemSnapshot> snapshots = repository_.readSession(sessionId, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Could not read session"), error);
        return;
    }
    DiagnosticEngine analyzer;
    QHash<QString, DiagnosticEvent> latestById;
    for (const SystemSnapshot& snapshot : snapshots) {
        for (DiagnosticEvent& event : analyzer.consume(snapshot)) {
            latestById.insert(event.id, std::move(event));
        }
    }
    QVector<DiagnosticEvent> results;
    results.reserve(latestById.size());
    for (auto it = latestById.cbegin(); it != latestById.cend(); ++it) {
        results.push_back(it.value());
    }
    std::sort(results.begin(), results.end(), [](const DiagnosticEvent& left, const DiagnosticEvent& right) {
        return left.startedAt < right.startedAt;
    });
    if (!repository_.replaceEvents(sessionId, results, &error)) {
        QMessageBox::warning(this, QStringLiteral("Could not save re-analysis"), error);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Re-analysis complete: %1 event(s) saved.").arg(results.size()), 8000);
    if (sessionId == currentSessionId_) {
        refreshEvents();
    }
    refreshSessions();
}

void MainWindow::exportSelectedSession(ReportFormat format) {
    if (reportSessions_ == nullptr || reportSessions_->currentIndex() < 0) {
        statusBar()->showMessage(QStringLiteral("Select a session to export."), 5000);
        return;
    }
    const QString sessionId = reportSessions_->currentData().toString();
    const auto sessionIt = std::find_if(sessions_.cbegin(), sessions_.cend(), [&](const SessionRecord& item) {
        return item.id == sessionId;
    });
    if (sessionIt == sessions_.cend()) {
        statusBar()->showMessage(QStringLiteral("The selected session is no longer available."), 5000);
        return;
    }

    QString filter;
    QString defaultName;
    switch (format) {
    case ReportFormat::Json:
        filter = QStringLiteral("JSON files (*.json)");
        defaultName = QStringLiteral("ssm-report.json");
        break;
    case ReportFormat::Csv:
        filter = QStringLiteral("CSV files (*.csv)");
        defaultName = QStringLiteral("ssm-report.csv");
        break;
    case ReportFormat::Html:
        filter = QStringLiteral("HTML files (*.html)");
        defaultName = QStringLiteral("ssm-report.html");
        break;
    }
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export report"), defaultName, filter);
    if (path.isEmpty()) {
        return;
    }

    QString error;
    const QVector<SystemSnapshot> snapshots = repository_.readSession(sessionId, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Export failed"), error);
        return;
    }
    const QVector<DiagnosticEvent> events = repository_.readEvents(sessionId, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Export failed"), error);
        return;
    }
    if (!ReportExporter::exportSession(*sessionIt, snapshots, events, path, format, &error)) {
        QMessageBox::warning(this, QStringLiteral("Export failed"), error);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Report saved to %1").arg(path), 10'000);
}

const ProcessSnapshot* MainWindow::selectedProcess(bool fromTree) const {
    if (fromTree) {
        if (processTreeView_ == nullptr || !processTreeView_->currentIndex().isValid()) {
            return nullptr;
        }
        const QModelIndex proxyIndex = processTreeView_->currentIndex();
        const QModelIndex sourceIndex = processTreeProxy_->mapToSource(proxyIndex);
        bool ok = false;
        const std::uint32_t pid = processTreeModel_->data(
            sourceIndex.siblingAtColumn(1), Qt::DisplayRole).toUInt(&ok);
        if (!ok) {
            return nullptr;
        }
        const auto it = std::find_if(latestSnapshot_.processes.cbegin(), latestSnapshot_.processes.cend(),
                                     [pid](const ProcessSnapshot& process) { return process.pid == pid; });
        return it == latestSnapshot_.processes.cend() ? nullptr : &*it;
    }
    if (processTableView_ == nullptr || !processTableView_->currentIndex().isValid()) {
        return nullptr;
    }
    const QModelIndex sourceIndex = processTableProxy_->mapToSource(processTableView_->currentIndex());
    return processTableModel_->processAt(sourceIndex.row());
}

void MainWindow::showSelectedProcess(bool fromTree) {
    const ProcessSnapshot* process = selectedProcess(fromTree);
    if (process == nullptr) {
        statusBar()->showMessage(QStringLiteral("Select a process first."), 5000);
        return;
    }
    QString startTime = QStringLiteral("N/A");
    constexpr std::uint64_t windowsToUnixEpoch100ns = 116'444'736'000'000'000ULL;
    if (process->creationTime100ns >= windowsToUnixEpoch100ns) {
        const std::uint64_t unixMilliseconds =
            (process->creationTime100ns - windowsToUnixEpoch100ns) / 10'000ULL;
        startTime = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(unixMilliseconds), QTimeZone::utc())
                        .toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"));
    }
    const QString details = QStringLiteral(
        "Name: %1\nPID: %2\nParent PID: %3\nCreated: %4\nPath: %5\n\n"
        "CPU share: %6\nWorking set: %7\nPrivate bytes: %8\nThreads: %9\nHandles: %10\n"
        "Read I/O: %11\nWrite I/O: %12")
        .arg(process->name)
        .arg(process->pid)
        .arg(process->parentPid)
        .arg(startTime)
        .arg(process->path.isEmpty() ? QStringLiteral("N/A") : process->path)
        .arg(formatPercent(process->cpuPercent))
        .arg(formatBytes(process->workingSetBytes))
        .arg(formatBytes(process->privateBytes))
        .arg(process->threadCount.has_value() ? QString::number(*process->threadCount) : QStringLiteral("N/A"))
        .arg(process->handleCount.has_value() ? QString::number(*process->handleCount) : QStringLiteral("N/A"))
        .arg(formatBytes(process->readBytes))
        .arg(formatBytes(process->writeBytes));
    QMessageBox::information(this, QStringLiteral("Process details"), details);
}

} // namespace ssm
