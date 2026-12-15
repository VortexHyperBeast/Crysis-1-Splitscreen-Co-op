#pragma once

class CPlayer;
struct SCharacterMoveRequest;

namespace CoopNavigation
{
// Applies the level's native navigation and this agent's own movement limits.
void ConstrainMovement(CPlayer& actor, SCharacterMoveRequest& request, float frameTime);
}
