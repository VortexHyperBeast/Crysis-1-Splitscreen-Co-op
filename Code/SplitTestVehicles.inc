// Vehicle and fixed gun helpers of split_test, part of SplitTest.cpp (inside its unnamed namespace, before Command). See SplitTest.h.
// <id> = the entity id from "split_test vehicles", good until the level changes; a name without spaces works too.

IEntity* ThingArg(const char* text)
{
    const EntityId id = EntityId(strtoul(text, nullptr, 10));
    IEntity* entity = id ? gEnv->pEntitySystem->GetEntity(id) : gEnv->pEntitySystem->FindEntityByName(text);
    if (!entity) CryLogAlways("[SplitTest] there is no %s", text);
    return entity;
}

IVehicle* VehicleArg(const char* text)
{
    IEntity* entity = ThingArg(text);
    IVehicle* vehicle = entity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
    if (entity && !vehicle) CryLogAlways("[SplitTest] %s is no vehicle", text);
    return vehicle;
}

const char* MoveKind(IVehicle* vehicle)
{
    IVehicleMovement* movement = vehicle->GetMovement();
    if (!movement) return "none";
    switch (movement->GetMovementType())
    {
    case IVehicleMovement::eVMT_Sea: return "sea";
    case IVehicleMovement::eVMT_Air: return "air";
    case IVehicleMovement::eVMT_Land: return "land";
    case IVehicleMovement::eVMT_Amphibious: return "amphibious";
    default: return "other";
    }
}

// One line per vehicle, seat and fixed gun; names last, they may hold spaces.
void ListVehicles()
{
    IVehicleSystem* system = g_pGame->GetIGameFramework()->GetIVehicleSystem();
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    std::set<EntityId> guns;
    int count = 0, mounts = 0;
    IVehicleIteratorPtr vehicles = system->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        if (!entity) continue;
        ++count;
        const Vec3 at = entity->GetWorldPos();
        CryLogAlways("[SplitTest] VEHICLE id=%u class=%s type=%s placed=%d hidden=%d destroyed=%d attached=%d seats=%d pos=%.1f,%.1f,%.1f name=%s", unsigned(entity->GetId()),
            entity->GetClass()->GetName(), MoveKind(vehicle), entity->GetGuid() ? 1 : 0, entity->IsHidden() ? 1 : 0, vehicle->IsDestroyed() ? 1 : 0, entity->GetParent() ? 1 : 0,
            int(vehicle->GetSeatCount()), at.x, at.y, at.z, entity->GetName());
        for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
        {
            IVehicleSeat* seat = vehicle->GetSeatById(id);
            if (!seat) continue;
            string weapons;
            for (int i = 0; i < vehicle->GetWeaponCount(); ++i)
            {
                const EntityId gun = vehicle->GetWeaponId(i);
                guns.insert(gun);
                IItem* item = vehicle->GetWeaponParentSeat(gun) == seat ? items->GetItem(gun) : nullptr;
                if (!item) continue;
                if (!weapons.empty()) weapons += ",";
                weapons += item->GetEntity()->GetClass()->GetName();
            }
            IEntity* passenger = seat->GetPassenger() ? gEnv->pEntitySystem->GetEntity(seat->GetPassenger()) : nullptr;
            CryLogAlways("[SplitTest] VSEAT id=%u seat=%d driver=%d gunner=%d locked=%d weapons=%s label=%s passenger=%s", unsigned(entity->GetId()), int(id), seat->IsDriver() ? 1 : 0,
                seat->IsGunner() ? 1 : 0, seat->IsLocked() ? 1 : 0, weapons.empty() ? "none" : weapons.c_str(), seat->GetSeatName() ? seat->GetSeatName() : "?", passenger ? passenger->GetName() : "none");
        }
    }
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        IItem* item = items->GetItem(entity->GetId());
        if (!item || guns.count(entity->GetId()) || !static_cast<CItem*>(item)->IsMounted()) continue;
        ++mounts;
        const Vec3 at = entity->GetWorldPos();
        IEntity* owner = item->GetOwnerId() ? gEnv->pEntitySystem->GetEntity(item->GetOwnerId()) : nullptr;
        CryLogAlways("[SplitTest] MOUNT id=%u class=%s hidden=%d attached=%d pos=%.1f,%.1f,%.1f owner=%s name=%s", unsigned(entity->GetId()), entity->GetClass()->GetName(),
            entity->IsHidden() ? 1 : 0, entity->GetParent() ? 1 : 0, at.x, at.y, at.z, owner ? owner->GetName() : "none", entity->GetName());
    }
    CryLogAlways("[SplitTest] vehicles=%d mounts=%d level=%s", count, mounts, level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : "none");
}

// Open water, 120 m long and 20 m wide, at least 3 m deep.
bool DeepStrip(const Vec3& start, const Vec3& along)
{
    I3DEngine* world = gEnv->p3DEngine;
    const Vec3 across(along.y, -along.x, 0);
    const int size = world->GetTerrainSize();
    for (float side : { 0.0f, -10.0f, 10.0f })
        for (float distance = -10; distance <= 120; distance += 10)
        {
            Vec3 at = start + along * distance + across * side;
            if (at.x < 50 || at.y < 50 || at.x > size - 50 || at.y > size - 50) return false;
            at.z = world->GetTerrainElevation(at.x, at.y);
            const float water = world->GetWaterLevel(&at);
            if (water < at.z + 3) return false;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, water + 12), Vec3(0, 0, -14), ent_static, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) return false;
        }
    for (float distance = 0; distance <= 120; distance += 40)
        if (Forbidden(start + along * distance)) return false;
    return true;
}

bool FindWater(const Vec3& centre, Vec3& start, Vec3& along)
{
    for (int ring = 0; ring <= 60; ++ring)
        for (int x = -ring; x <= ring; ++x)
            for (int y = -ring; y <= ring; y += (x == -ring || x == ring || !ring) ? 1 : ring * 2)
                for (int turn = 0; turn < 4; ++turn)
                {
                    start = centre + Vec3(x * 30.0f, y * 30.0f, 0);
                    along = Matrix33::CreateRotationZ(turn * gf_PI * 0.5f).GetColumn1();
                    if (!DeepStrip(start, along)) continue;
                    start.z = gEnv->p3DEngine->GetWaterLevel(&start);
                    return true;
                }
    return false;
}

// A boat goes to open water, everything else to flat open ground, as near to where it stands as possible.
void PlaceVehicle(IVehicle* vehicle)
{
    IEntity* entity = vehicle->GetEntity();
    const char* kind = MoveKind(vehicle);
    if (vehicle->IsDestroyed() || entity->GetParent() || !entity->GetGuid())
    {
        CryLogAlways("[SplitTest] place: no, %s", vehicle->IsDestroyed() ? "it is a wreck" : entity->GetParent() ? "it hangs on something" : "it was not placed by the level");
        return;
    }
    for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
        if (IVehicleSeat* seat = vehicle->GetSeatById(id))
            if (seat->GetPassenger()) { CryLogAlways("[SplitTest] place: no, somebody sits in it"); return; }
    const bool boat = !stricmp(kind, "sea");
    Vec3 start, along;
    if (boat ? !FindWater(entity->GetWorldPos(), start, along) : !FindFlat(entity->GetWorldPos(), start, along))
    {
        CryLogAlways("[SplitTest] place: no, no %s near it", boat ? "deep open water" : "flat open ground");
        return;
    }
    const bool hidden = entity->IsHidden();
    if (hidden) entity->Hide(false);   // CCoopVisibility tells the windows
    AABB box;
    entity->GetLocalBounds(box);
    start.z += boat ? 0.3f : max(0.7f, 0.3f - box.min.z);
    PlaceCoopVTOL(*Rules(), *vehicle, start, Quat::CreateRotationVDir(along));   // on every peer, any vehicle
    pe_action_awake wake;
    if (entity->GetPhysics()) entity->GetPhysics()->Action(&wake);
    CryLogAlways("[SplitTest] place: ok id=%u type=%s at %.1f,%.1f,%.1f, 100 m free towards %.2f,%.2f%s", unsigned(entity->GetId()), kind, start.x, start.y, start.z, along.x, along.y,
        hidden ? ", was hidden" : "");
}

// Where a player on foot stands beside a thing, and what they look at. side: 0 right, 1 left, 2 behind, 3 in front.
Vec3 BesidePoint(IEntity* entity, int side, float gap, Vec3& middle, bool& swims)
{
    AABB box;
    entity->GetLocalBounds(box);
    const Matrix34 tm = entity->GetWorldTM();
    const Vec3 centre = box.GetCenter();
    Vec3 at = centre;
    if (side == 0) at.x = box.max.x + gap; else if (side == 1) at.x = box.min.x - gap;
    else if (side == 2) at.y = box.min.y - gap; else at.y = box.max.y + gap;
    middle = tm.TransformPoint(centre);
    at = tm.TransformPoint(at);
    const float water = gEnv->p3DEngine->GetWaterLevel(&at);
    ray_hit hit;
    const bool floor = Solid(at + Vec3(0, 0, 2), Vec3(0, 0, -12), hit);
    swims = !floor || hit.pt.z < water - 1.3f;
    at.z = swims ? water - 1.0f : hit.pt.z + 0.05f;
    return at;
}

void Beside(CActor* player, IEntity* entity, int side, float gap)
{
    if (player->GetLinkedVehicle()) { CryLogAlways("[SplitTest] beside: %s must be on foot", player->GetEntity()->GetName()); return; }
    Vec3 middle;
    bool swims = false;
    const Vec3 at = BesidePoint(entity, side, gap, middle, swims);
    Vec3 look = middle - at;
    look.z = 0;
    Rules()->MovePlayer(player, at, Ang3(Quat::CreateRotationVDir(look.GetNormalizedSafe(Vec3(0, 1, 0)))));
    LookLater(player, middle, 0);
    CryLogAlways("[SplitTest] beside: %s at %.1f,%.1f,%.1f side=%d of %s%s, press X in 3 s", player->GetEntity()->GetName(), at.x, at.y, at.z, side, entity->GetName(), swims ? ", in the water" : "");
}

// Straight into one certain seat, out of any other first. Several players may change at the same time.
struct SSeating { EntityId vehicle; TVehicleSeatId seat; int step; float at; };
std::map<EntityId, SSeating> g_seating;

void UpdateSeating(float now)
{
    for (auto it = g_seating.begin(); it != g_seating.end();)
    {
        SSeating& wish = it->second;
        if (now < wish.at) { ++it; continue; }
        CActor* actor = ActorOf(it->first);
        IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(wish.vehicle);
        IVehicleSeat* seat = vehicle ? vehicle->GetSeatById(wish.seat) : nullptr;
        string why;
        if (!actor || actor->GetHealth() <= 0) why = "the player is gone or dead";
        else if (!seat || vehicle->IsDestroyed()) why = "no such seat";
        else if (wish.step == 0)
        {
            IVehicle* now_in = actor->GetLinkedVehicle();
            IVehicleSeat* own = now_in ? now_in->GetSeatForPassenger(it->first) : nullptr;
            if (own == seat) wish.step = 3;
            else
            {
                if (own) own->Exit(false, true);
                wish.step = 1;
                wish.at = now + (own ? 0.7f : 0.0f);
            }
            ++it;
            continue;
        }
        else if (wish.step == 1)
        {
            wish.step = 2;
            if (actor->GetEntity()->GetWorldPos().GetDistance(vehicle->GetEntity()->GetWorldPos()) > 15)
            {
                Vec3 middle;
                bool swims;
                Rules()->MovePlayer(actor, BesidePoint(vehicle->GetEntity(), 0, 1, middle, swims), Ang3(ZERO));
                wish.at = now + 1.5f;
            }
            ++it;
            continue;
        }
        else if (wish.step == 2)
        {
            if (seat->GetPassenger()) why = "somebody sits there";
            else if (seat->IsLocked()) why = "it is locked";
            else if (!seat->Enter(it->first, false)) why = "the seat refused";
            if (why.empty()) { wish.step = 3; wish.at = now + 1; ++it; continue; }
        }
        const bool in = why.empty() && seat->GetPassenger() == it->first;
        CryLogAlways("[SplitTest] SEAT %s vehicle=%u seat=%d ok=%d %s", actor ? actor->GetEntity()->GetName() : "?", unsigned(wish.vehicle), int(wish.seat), in ? 1 : 0,
            in ? "" : why.empty() ? "is not in it a second later" : why.c_str());
        it = g_seating.erase(it);
    }
}

// After getting out: beside the vehicle and on a floor or in the water, or on, in or below it?
void Stands(CActor* player, IVehicle* vehicle)
{
    const Vec3 at = player->GetEntity()->GetWorldPos();
    AABB box;
    vehicle->GetEntity()->GetLocalBounds(box);
    const Vec3 own = vehicle->GetEntity()->GetWorldTM().GetInverted().TransformPoint(at);
    const bool inside = own.x > box.min.x + 0.15f && own.x < box.max.x - 0.15f && own.y > box.min.y + 0.15f && own.y < box.max.y - 0.15f && own.z < box.max.z + 0.5f && own.z > box.min.z - 2;
    const Vec3 near_(clamp_tpl(own.x, box.min.x, box.max.x), clamp_tpl(own.y, box.min.y, box.max.y), clamp_tpl(own.z, box.min.z, box.max.z));
    ray_hit hit;
    const bool floor = Solid(at + Vec3(0, 0, 0.5f), Vec3(0, 0, -30), hit);
    const float ground = gEnv->p3DEngine->GetTerrainElevation(at.x, at.y);
    CryLogAlways("[SplitTest] STANDS %s health=%d invehicle=%d inside=%d away=%.1f above=%.1f overterrain=%.1f underwater=%.1f", player->GetEntity()->GetName(), player->GetHealth(),
        player->GetLinkedVehicle() ? 1 : 0, inside ? 1 : 0, own.GetDistance(near_), floor ? at.z - hit.pt.z : 99.0f, at.z - ground, gEnv->p3DEngine->GetWaterLevel(&at) - at.z);
}

void Wreck(IVehicle* vehicle)
{
    for (int i = 0; i < 5 && !vehicle->IsDestroyed(); ++i) vehicle->OnHit(vehicle->GetEntityId(), 0, 10000, vehicle->GetEntity()->GetWorldPos(), 0, "normal", false);
    CryLogAlways("[SplitTest] wreck: id=%u destroyed=%d", unsigned(vehicle->GetEntityId()), vehicle->IsDestroyed() ? 1 : 0);
}

// What a player on foot fires in the next seconds, a fixed gun as well: shots that the server saw, and what they hold at the end.
int CountShots(IWeapon* weapon);
EntityId g_fired_by = 0;
float g_fired_until = 0;
int g_fired_from = -1;

void UpdateFired(float now)
{
    if (!g_fired_by) return;
    CActor* actor = ActorOf(g_fired_by);
    IItem* item = actor ? actor->GetCurrentItem() : nullptr;
    IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
    const int shots = CountShots(weapon);
    if (g_fired_from < 0) g_fired_from = shots;
    if (actor && now < g_fired_until) return;
    CryLogAlways("[SplitTest] FIRED %s weapon=%s mounted=%d shots=%d health=%d", actor ? actor->GetEntity()->GetName() : "nobody", item ? item->GetEntity()->GetClass()->GetName() : "nothing",
        item && static_cast<CItem*>(item)->IsMounted() ? 1 : 0, shots - g_fired_from, actor ? actor->GetHealth() : 0);
    g_fired_by = 0;
}

// False = not one of these commands.
bool VehicleCommand(const char* verb, const char* a, const char* b, const char* c, const char* d)
{
    if (!stricmp(verb, "vehicles")) { ListVehicles(); return true; }
    if (!stricmp(verb, "place") && *a) { if (IVehicle* vehicle = VehicleArg(a)) PlaceVehicle(vehicle); return true; }
    if (!stricmp(verb, "wreck") && *a) { if (IVehicle* vehicle = VehicleArg(a)) Wreck(vehicle); return true; }
    if (!stricmp(verb, "fired") && *a)
    {
        if (CActor* actor = PlayerArg(a))
        {
            g_fired_by = actor->GetEntityId();
            g_fired_until = gEnv->pTimer->GetCurrTime() + (atof(b) > 0 ? float(atof(b)) : 5.0f);
            g_fired_from = -1;
        }
        return true;
    }
    const bool beside = !stricmp(verb, "beside"), seat = !stricmp(verb, "seat"), stands = !stricmp(verb, "stands");
    if ((!beside && !seat && !stands) || !*a || !*b) return false;
    CActor* player = PlayerArg(a);
    if (!player) return true;
    if (beside) { if (IEntity* entity = ThingArg(b)) Beside(player, entity, atoi(c), *d ? float(atof(d)) : 1.0f); return true; }
    IVehicle* vehicle = VehicleArg(b);
    if (vehicle && stands) Stands(player, vehicle);
    if (vehicle && seat)
    {
        const SSeating wish = { vehicle->GetEntityId(), TVehicleSeatId(atoi(c)), 0, 0 };
        g_seating[player->GetEntityId()] = wish;
    }
    return true;
}
