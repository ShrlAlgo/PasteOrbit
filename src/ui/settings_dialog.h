#pragma once

#include "app_settings.h"

#include <QDialog>
#include <QHash>
#include <QPixmap>

class QAbstractButton;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTabBar;
class QStackedWidget;

class SettingsDialog final : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(AppSettings settings, QString databasePath, QString settingsPath, QWidget *parent = nullptr);

signals:
    void hideRequested();
    void settingsChanged(const AppSettings &settings);
    void shortcutCaptureChanged(bool active);
    void checkUpdatesRequested();
    void storageOperationStarted();
    void storageOperationFinished(bool restored);

protected:
    void done(int result) override;
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void applyTheme();
    QWidget *createPage(const QString &headingKey = {});
    void addCard(QWidget *page, const QString &titleKey, const QString &descriptionKey, QWidget *control);
    void loadControls(const AppSettings &settings);
    void saveControls();
    void persist(bool preserveSkippedVersion = true);
    void chooseProcesses();
    void filterProcesses(const QString &text);
    void syncProcessSelection();
    void syncProcessTags();
    void addExcludedProcesses();
    void restoreDefaults();
    void exportBackup();
    void restoreBackup();
    void updateLanSyncUi();
    void syncLanSyncPeersUi();
    void pairRemoteComputer();
    void refreshLocalization();

    AppSettings settings_;
    QString databasePath_;
    QString settingsPath_;
    QAbstractButton *startup_ = nullptr;
    QAbstractButton *administrator_ = nullptr;
    QAbstractButton *monitorText_ = nullptr;
    QAbstractButton *normalizeUnicodeText_ = nullptr;
    QAbstractButton *restoreClipboardAfterPaste_ = nullptr;
    QAbstractButton *moveToTopAfterPaste_ = nullptr;
    QAbstractButton *monitorImages_ = nullptr;
    QAbstractButton *monitorFiles_ = nullptr;
    QAbstractButton *lanSyncEnabled_ = nullptr;
    QAbstractButton *interceptWinV_ = nullptr;
    QWidget *lanSyncPanel_ = nullptr;
    QLabel *lanSyncQr_ = nullptr;
    QLabel *lanSyncUrl_ = nullptr;
    QWidget *lanSyncPeersBox_ = nullptr;
    bool lanSyncShortcutsQrMode_ = false;
    QString lanSyncIp_;
    QString lanSyncCacheKey_;
    QPixmap lanSyncWebPixmap_;
    QPixmap lanSyncShortcutsPixmap_;
    QComboBox *theme_ = nullptr;
    QComboBox *language_ = nullptr;
    QComboBox *retention_ = nullptr;
    QComboBox *maximumEntries_ = nullptr;
    QLineEdit *excludedApplications_ = nullptr;
    QWidget *processTags_ = nullptr;
    QWidget *processPicker_ = nullptr;
    QListWidget *processList_ = nullptr;
    QTabBar *navigation_ = nullptr;
    QStackedWidget *tabs_ = nullptr;
    QHash<QString, QPushButton *> shortcuts_;
    bool loading_ = false;
    bool storageBusy_ = false;
};
