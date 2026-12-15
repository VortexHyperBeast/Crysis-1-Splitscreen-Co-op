#pragma once
#include <IFlowSystem.h>

// Use the original engine node so latitude/longitude keep SP's conversion.
inline bool ApplyIslandMoon(float latitude, float longitude)
{
    IFlowSystem* flow = gEnv->pSystem->GetIFlowSystem();
    if (!flow) return false;
    IFlowGraphPtr graph = flow->CreateFlowGraph();
    if (!graph) return false;
    const TFlowNodeId node = graph->CreateNode("Environment:MoonDirection", "IslandMoon");
    if (node == InvalidFlowNodeId) return false;
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    TFlowPortId lat = InvalidFlowPortId, lon = InvalidFlowPortId, set = InvalidFlowPortId;
    if (config.pInputPorts)
        for (TFlowPortId port = 0; config.pInputPorts[port].name; ++port)
        {
            const char* name = config.pInputPorts[port].name;
            if (strcmp(name, "Latitude") == 0) lat = port;
            else if (strcmp(name, "Longitude") == 0) lon = port;
            else if (strcmp(name, "Set") == 0) set = port;
        }
    if (lat == InvalidFlowPortId || lon == InvalidFlowPortId || set == InvalidFlowPortId) return false;
    graph->SetEnabled(true);
    graph->SetActive(true);
    if (!graph->SetInputValue(node, lat, TFlowInputData(latitude)) ||
        !graph->SetInputValue(node, lon, TFlowInputData(longitude))) return false;
    graph->InitializeValues();
    graph->ActivatePort(SFlowAddress(node, set, false), true);
    graph->Update();
    Vec3 rotation(ZERO), direction(ZERO);
    gEnv->p3DEngine->GetGlobalParameter(E3DPARAM_SKY_MOONROTATION, rotation);
    gEnv->p3DEngine->GetGlobalParameter(E3DPARAM_NIGHSKY_MOON_DIRECTION, direction);
    CryLogAlways("[CrysisCoop] TOD moon latitude=%.3f longitude=%.3f rotation=%.3f,%.3f,%.3f direction=%.3f,%.3f,%.3f",
        latitude, longitude, rotation.x, rotation.y, rotation.z, direction.x, direction.y, direction.z);
    return true;
}
