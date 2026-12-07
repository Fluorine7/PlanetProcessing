#pragma once
#include "catalog.h"

struct WorkflowStage {
    ProcessStep process;
    // Forward a report as a parameter while retaining the source media.
    QString forwardReport;
};
QVector<WorkflowStage> workflowStages(const ProcessStep& step);
QVariantMap scriptAnalysisParameters(const QVariantMap& params);
