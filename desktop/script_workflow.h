#pragma once
#include "catalog.h"

struct WorkflowStage {
    ProcessStep process;
    // Pass the original recording and its new quality report to the next stage.
    bool forwardRanking=false;
};
QVector<WorkflowStage> workflowStages(const ProcessStep& step);
QVariantMap scriptAnalysisParameters(const QVariantMap& params);
