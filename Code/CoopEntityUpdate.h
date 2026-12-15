#pragma once

struct IScriptTable;
typedef unsigned int EntityId;

// A single-player Lua entity (no Client/Server tables) keeps itself updating with
// self:Activate(1). In multiplayer every level entity gets a game object, which
// re-evaluates its own update slots each frame and deactivates such an entity
// again, so its OnUpdate never runs (Lightning stayed lit after its first
// strike). The script's Activate is mirrored to the game object's ForceUpdate.
namespace CoopEntityUpdate
{
void Install(IScriptTable* rules);
void Sweep(EntityId rules);
// Every frame: keeps forced entities active once they are shown.
void Update();
}
