#include "appearance.h"
#include <QApplication>
#include <QPalette>
#include <QPainter>
#include <QIcon>
#include <QPixmap>

void applyWorkspaceTheme(QApplication& app) {
    QPixmap icon(64,64);icon.fill(Qt::transparent);
    {
        QPainter p(&icon);p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor("#243449"));p.setPen(Qt::NoPen);p.drawRoundedRect(1,1,62,62,13,13);
        p.translate(32,32);p.rotate(-22);p.setBrush(QColor("#98c5e6"));p.drawEllipse(QPointF(),16,16);
        p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor("#e6bd82"),3));p.drawEllipse(QPointF(),26,7);
    }
    app.setWindowIcon(QIcon(icon));
    // Set the complete light content palette; Fusion otherwise inherits Windows'
    // dark text roles even on a stylesheet-painted light MDI background.
    app.setStyle("Fusion");
    QPalette p;
    const QColor ink("#172434"), panel("#eef1f5"), button("#e1e8f0");
    p.setColor(QPalette::Window,panel);
    p.setColor(QPalette::WindowText,ink);
    p.setColor(QPalette::Base,Qt::white);
    p.setColor(QPalette::AlternateBase,QColor("#e7edf3"));
    p.setColor(QPalette::Text,ink);
    p.setColor(QPalette::Button,button);
    p.setColor(QPalette::ButtonText,ink);
    p.setColor(QPalette::Highlight,QColor("#205787"));
    p.setColor(QPalette::HighlightedText,Qt::white);
    p.setColor(QPalette::PlaceholderText,QColor("#526172"));
    p.setColor(QPalette::Link,QColor("#175489"));
    p.setColor(QPalette::LinkVisited,QColor("#584785"));
    p.setColor(QPalette::ToolTipBase,QColor("#182636"));
    p.setColor(QPalette::ToolTipText,Qt::white);
    p.setColor(QPalette::Light,Qt::white);
    p.setColor(QPalette::Midlight,QColor("#ebeff4"));
    p.setColor(QPalette::Mid,QColor("#8794a2"));
    p.setColor(QPalette::Dark,QColor("#667381"));
    p.setColor(QPalette::Shadow,QColor("#364250"));
    p.setColor(QPalette::BrightText,Qt::white);
    for(auto role:{QPalette::WindowText,QPalette::Text,QPalette::ButtonText,QPalette::PlaceholderText})
        p.setColor(QPalette::Disabled,role,QColor("#526172"));
    p.setColor(QPalette::Disabled,QPalette::Button,QColor("#dae1e8"));
    app.setPalette(p);
    app.setStyleSheet(R"(
        QMainWindow,QDockWidget,QMenuBar,QMenu,QToolBar,QStatusBar {
            background:#202a38; color:#edf2f8;
        }
        QMenu::item:selected,QMenuBar::item:selected,QMenuBar::item:pressed {
            background:#415976; color:white;
        }
        QMenu::item:disabled { color:#adbac9; }
        QToolBar { spacing:6px; padding:4px; border:0; }
        QToolBar QToolButton { padding:5px; color:#edf2f8; background:#202a38; }
        QToolBar QToolButton:hover { background:#34465c; }
        QTreeWidget,QPlainTextEdit { background:#202a38; color:#edf2f8; border:0; }
        QTreeWidget::item { padding:3px; }
        QTreeWidget::item:selected { background:#415976; color:white; }
        QListWidget#containerList { background:#ffffff; alternate-background-color:#f0f4f8; color:#172434; }
        QListWidget#containerList::item:selected { background:#205787; color:white; }
        QDockWidget::title { padding:8px; }
        QStatusBar { padding-left:8px; }
        QMdiSubWindow { background:#eef1f5; color:#172434; }
        QMdiSubWindow QLabel,QMdiSubWindow QCheckBox { color:#172434; }
        QComboBox,QLineEdit,QAbstractSpinBox,QComboBox QAbstractItemView {
            background-color:#ffffff; color:#172434;
            selection-background-color:#205787; selection-color:white;
        }
        QToolTip { background:#182636; color:#ffffff; border:1px solid #758697; }
        QPushButton#previewButton:checked, QPushButton#previewChain:checked { background:#275b8a;color:white;border:2px solid #193f62;border-radius:3px;padding:2px 7px; }
        QToolButton#processDrag { padding:4px 10px; background:#dbeafa; color:#123954;
            border:1px solid #6887a1; border-radius:4px; }
        QToolButton#processDrag:hover { background:#c7def4; }
        QToolButton#processDrag:disabled { background:#dae1e8; color:#526172; }
    )");
}
