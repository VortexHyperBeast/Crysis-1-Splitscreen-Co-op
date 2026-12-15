#pragma once
#include <IEntity.h>

// The Warrior's cannons and hatch are spawned at run time by each peer's own script, so
// the server's and each client's copies have their own entity ids (equal only by chance),
// and the network (which carries a lock's entity as a net-bound id) knows none of them. A lock on one
// travels as entity 0 with the server's id in the part field; a client maps that id
// to its own copy. Any other lock is unchanged.
namespace CoopWarrior
{
EntityId LocalEntity(EntityId serverId);
EntityId ServerEntity(EntityId localId);
// A client's request: the target is its own copy; on the wire it is the server's.
void EncodeToServer(EntityId& entity, int& part);
// The server: an entity without a game object is not net-bound, so it is named by its id.
void EncodeFromServer(EntityId& entity, int& part);
// Either receiver: back to an entity id (a client's own copy, the server's own entity).
void Decode(EntityId& entity, int& part, bool client);
}
