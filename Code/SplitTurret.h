#pragma once

// Two players in a tank, an APC or the hovercraft: player at the wheel drives and looks around freely, the first player in
// another seat has the turret: aims it, fires both of its weapons and looks along it. Alone (nobody else in, or soldiers of
// the game in the other seats) everything stays as the game made it: the driver has both. Every machine works out by itself,
// every frame, who has which part, from who sits where; so nothing has to be sent for it, and a player who gets in, changes
// seats, dies or drops out hands the turret over at once.
// The other vehicles need nothing: jeeps, trucks and boats have their gun at a seat of its own, helicopter and VTOL too (the
// pilot's weapons are fixed to the nose), the anti-air tank has one seat only.
struct IVehicle;
struct SViewParams;
struct SMovementState;
class CPlayer;
struct IVehicleSeat;

namespace SplitTurret
{
enum ERole { Role_None, Role_Drives, Role_Aims };
ERole RoleOf(EntityId player);                                   // Role_None: nothing is split, the game's own rules

void Update();                                                   // every frame, server and windows (CCoopRules::PostUpdate; its Update is the HUD's and never runs on the server)
void Reset();                                                    // new rules = new level: the old vehicles and guns are gone
void Left(EntityId player);                                      // gets out of a vehicle: called before they are out
void Apply();                                                    // the turrets to where they point; after the vehicles' own update

// For the patched game code (cmake/PatchSplitTurret.cmake).
void Action(IVehicle* vehicle, int action, int mode, float value, EntityId player);            // instead of vehicle->OnAction
void View(SViewParams& view, CPlayer& player);                                                 // after vehicle->UpdateView
EntityId CurrentWeapon(IVehicle* vehicle, EntityId player, bool secondary = false);            // instead of vehicle->GetCurrentWeaponId
bool HasWeapon(IVehicle* vehicle, IVehicleSeat* seat, EntityId weapon);                       // whoever sits there fires this one
bool ShowsWeapons(IVehicleSeat* seat, EntityId player);                                        // instead of seat->IsDriver, for the vehicle's HUD
void Movement(EntityId player, SMovementState& state);                                         // where this player looks and aims
Vec3 AimToSend(EntityId player, const Vec3& look);               // the turret's direction goes out as seen from the hull ...
Vec3 AimReceived(EntityId player, const Vec3& look);             // ... and comes in here; returns the direction in the world

// The line on the screen after the parts were dealt out. alpha 0: none.
const char* Hint(float& alpha);
}
