#include "script_workflow.h"

namespace {
QVariantMap parametersFor(const Tool& tool,const QVariantMap& settings){
    QVariantMap values;
    for(const auto& field:tool.fields)values[field.key]=settings.value(field.key,field.initial);
    return values;
}
}
QVariantMap scriptAnalysisParameters(const QVariantMap& params){
    return parametersFor(*findTool("analyze"),params);
}
QVector<WorkflowStage> workflowStages(const ProcessStep& step){
    if(step.tool->engine!=Engine::Script)return {{step}};
    Q_ASSERT(step.tool->id=="script-as4");
    const auto settings=parametersFor(*step.tool,step.values);
    const QString scale=settings["scale"].toString();
    const auto* stack=findTool(scale=="1"?"stack":"drizzle");
    auto stacking=parametersFor(*stack,settings);
    QVector<WorkflowStage> stages;
    if(settings["selection"]=="全局排名选帧"){
        if(settings["ranking"].toString().isEmpty())
            stages.push_back({{findTool("analyze"),scriptAnalysisParameters(settings)},true});
        stages.push_back({{findTool("ranked-export"),{{"ranking",settings["ranking"]},{"percent",settings["percent"]},{"top",settings["top"]}}}});
        // The intermediate SER already contains just the selected source frames.
        stacking["percent"]=100;stacking["first"]=0;stacking["last"]=-1;stacking["step"]=1;
    }
    if(scale!="1")stacking["drizzle"]=scale;
    stages.push_back({{stack,stacking}});
    return stages;
}
