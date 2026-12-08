#include "appearance.h"
#include <QApplication>
#include <QPalette>
#include <QPainter>
#include <QIcon>
#include <QPixmap>

namespace {
WorkspaceTheme activeTheme = WorkspaceTheme::Dark;

QIcon workspaceIcon() {
    static const QIcon icon = [] {
        QPixmap px(64, 64);
        px.fill(Qt::transparent);
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor("#243449"));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(1, 1, 62, 62, 13, 13);
        p.translate(32, 32);
        p.rotate(-22);
        p.setBrush(QColor("#98c5e6"));
        p.drawEllipse(QPointF(), 16, 16);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#e6bd82"), 3));
        p.drawEllipse(QPointF(), 26, 7);
        return QIcon(px);
    }();
    return icon;
}
}

WorkspaceTheme currentWorkspaceTheme() {
    return activeTheme;
}

int automaticWorkspaceFontPixels(QSize available) {
    if (available.isEmpty())
        return 14;
    // Qt already expresses screen geometry in device-independent pixels.
    const int room = qMin(available.height(), available.width() * 2 / 3);
    return qBound(13, 13 + (room - 600) / 200, 18);
}

void applyWorkspaceTheme(QApplication& app, WorkspaceTheme theme) {
    activeTheme = theme;
    app.setWindowIcon(workspaceIcon());
    app.setStyle("Fusion");
    QPalette p;
    if (theme == WorkspaceTheme::Dark) {
        const QColor ink("#e8eff7"), window("#1f2835"), base("#151c26"), button("#2a3748");
        p.setColor(QPalette::Window, window);
        p.setColor(QPalette::WindowText, ink);
        p.setColor(QPalette::Base, base);
        p.setColor(QPalette::AlternateBase, QColor("#1a2330"));
        p.setColor(QPalette::Text, ink);
        p.setColor(QPalette::Button, button);
        p.setColor(QPalette::ButtonText, ink);
        p.setColor(QPalette::Highlight, QColor("#2c68a0"));
        p.setColor(QPalette::HighlightedText, Qt::white);
        p.setColor(QPalette::PlaceholderText, QColor("#9cb1c8"));
        p.setColor(QPalette::Link, QColor("#7fc0f7"));
        p.setColor(QPalette::LinkVisited, QColor("#b7a4f0"));
        p.setColor(QPalette::ToolTipBase, QColor("#141c27"));
        p.setColor(QPalette::ToolTipText, Qt::white);
        p.setColor(QPalette::Light, QColor("#3a4b61"));
        p.setColor(QPalette::Midlight, QColor("#2f3e51"));
        p.setColor(QPalette::Mid, QColor("#243040"));
        p.setColor(QPalette::Dark, QColor("#121821"));
        p.setColor(QPalette::Shadow, QColor("#0b0f15"));
        p.setColor(QPalette::BrightText, Qt::white);
        for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::PlaceholderText})
            p.setColor(QPalette::Disabled, role, QColor("#9bb0c7"));
        p.setColor(QPalette::Disabled, QPalette::Button, QColor("#212b38"));
        p.setColor(QPalette::Disabled, QPalette::Base, QColor("#18202b"));
        app.setPalette(p);
        app.setStyleSheet(R"(
            QMainWindow, QDockWidget, QMenuBar, QMenu, QToolBar, QStatusBar {
                background:#1a222e; color:#e8eff7;
            }
            QMenu { border:1px solid #35465b; padding:3px; }
            QMenu::item { padding:5px 22px 5px 12px; border-radius:3px; }
            QMenu::item:selected, QMenuBar::item:selected, QMenuBar::item:pressed {
                background:#2f4e70; color:#ffffff;
            }
            QMenu::item:disabled { color:#8fa4ba; }
            QMenu::separator { height:1px; background:#314054; margin:4px 8px; }
            QToolBar { spacing:4px; padding:4px 6px; border:0; border-bottom:1px solid #2b3849; }
            QToolBar::separator { width:1px; background:#324256; margin:4px 6px; }
            QToolBar QToolButton { padding:5px 8px; color:#e8eff7; background:transparent; border:1px solid transparent; border-radius:4px; }
            QToolBar QToolButton:hover { background:#2a384b; border-color:#425670; }
            QToolBar QToolButton:pressed, QToolBar QToolButton:checked { background:#2c68a0; color:#ffffff; }
            QToolBar QToolButton:disabled { color:#8fa4ba; }
            QTreeWidget, QPlainTextEdit { background:#18202c; color:#e8eff7; border:0; }
            QTreeWidget::item { padding:3px 4px; border-radius:3px; }
            QTreeWidget::item:hover { background:#253345; }
            QTreeWidget::item:selected { background:#2c68a0; color:#ffffff; }
            QDockWidget::title { padding:7px 8px; background:#161d27; border-bottom:1px solid #2a3748; font-weight:600; }
            QStatusBar { padding-left:8px; border-top:1px solid #2a3748; color:#c8d6e5; }
            QMdiSubWindow { background:#1f2835; color:#e8eff7; border:1px solid #38495f; }
            QMdiSubWindow QLabel, QMdiSubWindow QCheckBox, QMdiSubWindow QRadioButton { color:#e8eff7; }
            QMdiSubWindow QCheckBox:disabled, QMdiSubWindow QRadioButton:disabled, QMdiSubWindow QLabel:disabled { color:#9bb0c7; }
            QScrollArea { background:transparent; border:0; }
            QTabWidget::pane { border:1px solid #344458; background:#1d2633; border-radius:4px; }
            QTabBar::tab { background:#18202b; color:#c4d3e3; padding:6px 12px; border:1px solid #304053; border-bottom:0; border-top-left-radius:4px; border-top-right-radius:4px; margin-right:2px; }
            QTabBar::tab:selected { background:#253244; color:#ffffff; border-color:#455b75; }
            QTabBar::tab:hover:!selected { background:#212c3b; }
            QListWidget#containerList, QListWidget#containerResults, QTableWidget, QTableView {
                background:#151c26; alternate-background-color:#1a2330; color:#e8eff7;
                border:1px solid #324255; border-radius:4px; gridline-color:#293647;
            }
            QListWidget#containerList::item:selected, QListWidget#containerResults::item:selected,
            QTableWidget::item:selected, QTableView::item:selected {
                background:#2c68a0; color:#ffffff;
            }
            QHeaderView::section {
                background:#222d3c; color:#dce7f2; padding:4px 6px; border:0; border-right:1px solid #314154; border-bottom:1px solid #314154;
            }
            QComboBox, QLineEdit, QAbstractSpinBox, QDateTimeEdit, QComboBox QAbstractItemView {
                background-color:#151c26; color:#e8eff7; border:1px solid #36475c; border-radius:4px; padding:3px 6px;
                selection-background-color:#2c68a0; selection-color:#ffffff;
            }
            QComboBox:focus, QLineEdit:focus, QAbstractSpinBox:focus, QDateTimeEdit:focus {
                border-color:#5394d4;
            }
            QComboBox:disabled, QLineEdit:disabled, QAbstractSpinBox:disabled {
                background-color:#1a222d; color:#9bb0c7; border-color:#2b3848;
            }
            QPushButton, QToolButton {
                background:#2a3748; color:#e8eff7; border:1px solid #3f526a; border-radius:4px; padding:4px 10px;
            }
            QWidget#assetPane QToolButton { padding:2px 5px; }
            QWidget#assetPane QToolButton:checked { background:#2c68a0; color:#ffffff; border-color:#74b4ee; }
            QPushButton:hover, QToolButton:hover { background:#34455b; border-color:#526b89; }
            QPushButton:pressed, QToolButton:pressed { background:#243040; }
            QPushButton:disabled, QToolButton:disabled { background:#212b38; color:#9bb0c7; border-color:#2c394a; }
            QPushButton#run { background:#296296; border-color:#4482ba; color:#ffffff; font-weight:600; }
            QPushButton#run:hover { background:#3273ae; }
            QPushButton#run:disabled { background:#212b38; color:#9bb0c7; border-color:#2c394a; }
            QPushButton#previewButton:checked, QPushButton#previewChain:checked {
                background:#2c68a0; color:#ffffff; border:2px solid #74b4ee; border-radius:4px; padding:3px 9px;
            }
            QToolButton#processDrag {
                padding:4px 10px; background:#234361; color:#e8f3ff;
                border:1px solid #4d80ad; border-radius:4px; font-weight:600;
            }
            QToolButton#processDrag:hover { background:#2c5478; border-color:#6ca4d6; }
            QToolButton#processDrag:disabled { background:#212b38; color:#9bb0c7; border-color:#2c394a; }
            QToolButton#advancedToggle {
                background:transparent; border:0; color:#a9c5e2; padding:3px 2px; font-weight:600; text-align:left;
            }
            QToolButton#advancedToggle:hover { color:#ffffff; }
            QSlider::groove:horizontal { height:4px; background:#314155; border-radius:2px; }
            QSlider::sub-page:horizontal { background:#4485c2; border-radius:2px; }
            QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:#d8e6f4; border:1px solid #4485c2; }
            QSlider::handle:horizontal:hover { background:#ffffff; }
            QProgressBar { background:#151c26; border:1px solid #35465b; border-radius:4px; text-align:center; color:#e8eff7; min-height:16px; }
            QProgressBar::chunk { background:#2f71ad; border-radius:3px; }
            QToolTip { background:#121923; color:#ffffff; border:1px solid #59728f; padding:4px 6px; }
            QSplitter::handle { background:#2d3b4d; }
        )");
        return;
    }

    // Complete high-contrast light content palette; Fusion otherwise inherits
    // Windows' dark text roles even on a stylesheet-painted light MDI background.
    const QColor ink("#172434"), panel("#eef1f5"), button("#e1e8f0");
    p.setColor(QPalette::Window, panel);
    p.setColor(QPalette::WindowText, ink);
    p.setColor(QPalette::Base, Qt::white);
    p.setColor(QPalette::AlternateBase, QColor("#e7edf3"));
    p.setColor(QPalette::Text, ink);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, ink);
    p.setColor(QPalette::Highlight, QColor("#205787"));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::PlaceholderText, QColor("#526172"));
    p.setColor(QPalette::Link, QColor("#175489"));
    p.setColor(QPalette::LinkVisited, QColor("#584785"));
    p.setColor(QPalette::ToolTipBase, QColor("#182636"));
    p.setColor(QPalette::ToolTipText, Qt::white);
    p.setColor(QPalette::Light, Qt::white);
    p.setColor(QPalette::Midlight, QColor("#ebeff4"));
    p.setColor(QPalette::Mid, QColor("#8794a2"));
    p.setColor(QPalette::Dark, QColor("#667381"));
    p.setColor(QPalette::Shadow, QColor("#364250"));
    p.setColor(QPalette::BrightText, Qt::white);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::PlaceholderText})
        p.setColor(QPalette::Disabled, role, QColor("#526172"));
    p.setColor(QPalette::Disabled, QPalette::Button, QColor("#dae1e8"));
    app.setPalette(p);
    app.setStyleSheet(R"(
        QMainWindow,QDockWidget,QMenuBar,QMenu,QToolBar,QStatusBar {
            background:#202a38; color:#edf2f8;
        }
        QMenu::item:selected,QMenuBar::item:selected,QMenuBar::item:pressed {
            background:#415976; color:white;
        }
        QMenu::item:disabled { color:#adbac9; }
        QToolBar { spacing:4px; padding:4px 6px; border:0; }
        QToolBar QToolButton { padding:5px 8px; color:#edf2f8; background:#202a38; border:1px solid transparent; border-radius:4px; }
        QToolBar QToolButton:hover { background:#34465c; }
        QTreeWidget,QPlainTextEdit { background:#202a38; color:#edf2f8; border:0; }
        QTreeWidget::item { padding:3px; }
        QTreeWidget::item:selected { background:#415976; color:white; }
        QListWidget#containerList,QListWidget#containerResults { background:#ffffff; alternate-background-color:#f0f4f8; color:#172434; }
        QListWidget#containerList::item:selected,QListWidget#containerResults::item:selected { background:#205787; color:white; }
        QDockWidget::title { padding:8px; }
        QStatusBar { padding-left:8px; }
        QMdiSubWindow { background:#eef1f5; color:#172434; }
        QWidget#assetPane QToolButton { padding:2px 5px; }
        QWidget#assetPane QToolButton:checked { background:#205787; color:#ffffff; }
        QMdiSubWindow QLabel,QMdiSubWindow QCheckBox,QMdiSubWindow QRadioButton { color:#172434; }
        QComboBox,QLineEdit,QAbstractSpinBox,QDateTimeEdit,QComboBox QAbstractItemView {
            background-color:#ffffff; color:#172434;
            selection-background-color:#205787; selection-color:white;
        }
        QToolTip { background:#182636; color:#ffffff; border:1px solid #758697; }
        QPushButton#previewButton:checked, QPushButton#previewChain:checked { background:#275b8a;color:white;border:2px solid #193f62;border-radius:3px;padding:2px 7px; }
        QToolButton#processDrag { padding:4px 10px; background:#dbeafa; color:#123954;
            border:1px solid #6887a1; border-radius:4px; }
        QToolButton#processDrag:hover { background:#c7def4; }
        QToolButton#processDrag:disabled { background:#dae1e8; color:#526172; }
        QToolButton#advancedToggle { background:transparent; border:0; color:#1e4d78; padding:3px 2px; font-weight:600; text-align:left; }
        QToolButton#advancedToggle:hover { color:#123454; }
    )");
}
