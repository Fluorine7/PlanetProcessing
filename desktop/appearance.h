#pragma once
#include <QSize>
class QApplication;
enum class WorkspaceTheme { Dark, Light };
void applyWorkspaceTheme(QApplication& app, WorkspaceTheme theme = WorkspaceTheme::Dark);
WorkspaceTheme currentWorkspaceTheme();
int automaticWorkspaceFontPixels(QSize available);
