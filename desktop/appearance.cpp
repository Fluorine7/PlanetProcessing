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

namespace {
void refreshWorkspaceStyle(QApplication& app) {
    // Keep the selected size explicit when Qt polishes controls for a new palette.
    const int pixels = app.font().pixelSize();
    QString style = pixels > 0 ? QString("QWidget { font-size:%1px; }\n").arg(pixels) : QString();
    style += QStringLiteral(R"(
        QMainWindow, QDockWidget, QMenuBar, QMenu, QToolBar, QStatusBar {
            background:palette(window); color:palette(window-text);
        }
        QMenu { border:1px solid palette(mid); padding:3px; }
        QMenu::item { padding:5px 22px 5px 12px; border-radius:3px; }
        QMenu::item:selected, QMenuBar::item:selected, QMenuBar::item:pressed {
            background:palette(highlight); color:palette(highlighted-text);
        }
        QMenu::item:disabled { color:palette(placeholder-text); }
        QMenu::separator { height:1px; background:palette(mid); margin:4px 8px; }
        QToolBar { spacing:4px; padding:4px 6px; border:0; border-bottom:1px solid palette(mid); }
        QToolBar::separator { width:1px; background:palette(mid); margin:4px 6px; }
        QToolBar QToolButton {
            padding:5px 8px; color:palette(window-text); background:transparent;
            border:1px solid transparent; border-radius:4px;
        }
        QToolBar QToolButton:hover { background:palette(midlight); border-color:palette(mid); }
        QToolBar QToolButton:pressed, QToolBar QToolButton:checked {
            background:palette(highlight); color:palette(highlighted-text);
        }
        QToolBar QToolButton:disabled { color:palette(placeholder-text); }
        QTreeWidget, QPlainTextEdit { background:palette(base); color:palette(text); border:0; }
        QTreeWidget::item { padding:3px 4px; border-radius:3px; }
        QTreeWidget::item:hover { background:palette(midlight); }
        QTreeWidget::item:selected { background:palette(highlight); color:palette(highlighted-text); }
        QDockWidget::title {
            padding:7px 8px; background:palette(alternate-base); border-bottom:1px solid palette(mid); font-weight:600;
        }
        QStatusBar { padding-left:8px; border-top:1px solid palette(mid); }
        QMdiSubWindow { background:palette(window); color:palette(window-text); border:1px solid palette(mid); }
        QMdiSubWindow QLabel, QMdiSubWindow QCheckBox, QMdiSubWindow QRadioButton { color:palette(window-text); }
        QMdiSubWindow QCheckBox:disabled, QMdiSubWindow QRadioButton:disabled, QMdiSubWindow QLabel:disabled {
            color:palette(placeholder-text);
        }
        QScrollArea { background:transparent; border:0; }
        QTabWidget::pane { border:1px solid palette(mid); background:palette(window); border-radius:4px; }
        QTabBar::tab {
            background:palette(alternate-base); color:palette(window-text); padding:6px 12px; border:1px solid palette(mid);
            border-bottom:0; border-top-left-radius:4px; border-top-right-radius:4px; margin-right:2px;
        }
        QTabBar::tab:selected { background:palette(button); color:palette(button-text); }
        QTabBar::tab:hover:!selected { background:palette(midlight); }
        QListWidget#containerList, QListWidget#containerResults, QTableWidget, QTableView {
            background:palette(base); alternate-background-color:palette(alternate-base); color:palette(text);
            border:1px solid palette(mid); border-radius:4px; gridline-color:palette(midlight);
        }
        QListWidget#containerList::item:selected, QListWidget#containerResults::item:selected,
        QTableWidget::item:selected, QTableView::item:selected {
            background:palette(highlight); color:palette(highlighted-text);
        }
        QHeaderView::section {
            background:palette(button); color:palette(button-text); padding:4px 6px; border:0;
            border-right:1px solid palette(mid); border-bottom:1px solid palette(mid);
        }
        QComboBox, QLineEdit, QAbstractSpinBox, QDateTimeEdit, QComboBox QAbstractItemView {
            background-color:palette(base); color:palette(text); border:1px solid palette(mid); border-radius:4px; padding:3px 6px;
            selection-background-color:palette(highlight); selection-color:palette(highlighted-text);
        }
        QComboBox:focus, QLineEdit:focus, QAbstractSpinBox:focus, QDateTimeEdit:focus { border-color:palette(link); }
        QComboBox:disabled, QLineEdit:disabled, QAbstractSpinBox:disabled {
            background-color:palette(alternate-base); color:palette(placeholder-text);
        }
        QPushButton, QToolButton {
            background:palette(button); color:palette(button-text); border:1px solid palette(mid); border-radius:4px; padding:4px 10px;
        }
        QWidget#assetPane QToolButton { padding:2px 5px; }
        QWidget#assetPane QToolButton:checked, QPushButton#previewButton:checked, QPushButton#previewChain:checked {
            background:palette(highlight); color:palette(highlighted-text); border-color:palette(link);
        }
        QPushButton:hover, QToolButton:hover { background:palette(midlight); border-color:palette(dark); }
        QPushButton:pressed, QToolButton:pressed { background:palette(alternate-base); }
        QPushButton:disabled, QToolButton:disabled {
            background:palette(button); color:palette(placeholder-text); border-color:palette(mid);
        }
        QToolButton[desktopShortcut="true"] {
            background:transparent; color:palette(window-text); border:1px solid transparent; border-radius:6px; padding:4px;
        }
        QToolButton[desktopShortcut="true"]:hover { background:palette(midlight); border-color:palette(mid); }
        QPushButton#run {
            background:palette(highlight); border-color:palette(link); color:palette(highlighted-text); font-weight:600;
        }
        QPushButton#run:hover { border-color:palette(highlighted-text); }
        QPushButton#run:disabled {
            background:palette(button); color:palette(placeholder-text); border-color:palette(mid);
        }
        QToolButton#processDrag {
            padding:4px 10px; background:palette(button); color:palette(link);
            border:1px solid palette(mid); border-radius:4px; font-weight:600;
        }
        QToolButton#processDrag:hover { background:palette(midlight); border-color:palette(link); }
        QToolButton#processDrag:disabled { color:palette(placeholder-text); border-color:palette(mid); }
        QToolButton#advancedToggle {
            background:transparent; border:0; color:palette(link); padding:3px 2px; font-weight:600; text-align:left;
        }
        QToolButton#advancedToggle:hover { color:palette(window-text); }
        QSlider::groove:horizontal { height:4px; background:palette(mid); border-radius:2px; }
        QSlider::sub-page:horizontal { background:palette(highlight); border-radius:2px; }
        QSlider::handle:horizontal {
            width:12px; height:12px; margin:-4px 0; border-radius:6px;
            background:palette(highlighted-text); border:1px solid palette(highlight);
        }
        QSlider::handle:horizontal:hover { border-color:palette(link); }
        QProgressBar {
            background:palette(base); border:1px solid palette(mid); border-radius:4px; text-align:center;
            color:palette(text); min-height:16px;
        }
        QProgressBar::chunk { background:palette(highlight); border-radius:3px; }
        QToolTip {
            background:palette(tooltip-base); color:palette(tooltip-text); border:1px solid palette(mid); padding:4px 6px;
        }
        QSplitter::handle { background:palette(mid); }
    )");
    app.setStyleSheet(style);
}

QPalette workspacePalette(WorkspaceTheme theme) {
    const bool light = theme == WorkspaceTheme::Light;
    const auto color = [light](const char* darkColor, const char* lightColor) {
        return QColor(light ? lightColor : darkColor);
    };
    QPalette p;
    const auto ink = color("#e8eff7", "#172434");
    p.setColor(QPalette::Window, color("#1a222e", "#eef1f5"));
    p.setColor(QPalette::WindowText, ink);
    p.setColor(QPalette::Base, color("#151c26", "#ffffff"));
    p.setColor(QPalette::AlternateBase, color("#18212d", "#e4eaf1"));
    p.setColor(QPalette::Text, ink);
    p.setColor(QPalette::Button, color("#2a3748", "#e1e8f0"));
    p.setColor(QPalette::ButtonText, ink);
    p.setColor(QPalette::Highlight, color("#2c68a0", "#205787"));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::PlaceholderText, color("#9cb1c8", "#526172"));
    p.setColor(QPalette::Link, color("#7fc0f7", "#175489"));
    p.setColor(QPalette::LinkVisited, color("#b7a4f0", "#584785"));
    p.setColor(QPalette::ToolTipBase, color("#141c27", "#182636"));
    p.setColor(QPalette::ToolTipText, Qt::white);
    p.setColor(QPalette::Light, color("#3a4b61", "#ffffff"));
    p.setColor(QPalette::Midlight, color("#2f3e51", "#eaf1f8"));
    p.setColor(QPalette::Mid, color("#35465b", "#b8c5d5"));
    p.setColor(QPalette::Dark, color("#121821", "#667381"));
    p.setColor(QPalette::Shadow, color("#0b0f15", "#364250"));
    p.setColor(QPalette::BrightText, Qt::white);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::PlaceholderText})
        p.setColor(QPalette::Disabled, role, color("#9bb0c7", "#526172"));
    p.setColor(QPalette::Disabled, QPalette::Button, color("#212b38", "#dae1e8"));
    p.setColor(QPalette::Disabled, QPalette::Base, color("#18202b", "#eef1f5"));
    return p;
}
}

void initializeWorkspaceAppearance(QApplication& app, WorkspaceTheme theme) {
    app.setWindowIcon(workspaceIcon());
    app.setStyle("Fusion");
    applyWorkspaceTheme(app, theme);
}

void applyWorkspaceTheme(QApplication& app, WorkspaceTheme theme) {
    activeTheme = theme;
    app.setPalette(workspacePalette(theme));
    refreshWorkspaceStyle(app);
}

void applyWorkspaceFont(QApplication& app, const QFont& font) {
    if (app.font() == font)
        return;
    app.setFont(font);
    refreshWorkspaceStyle(app);
}
