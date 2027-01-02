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

// Open water: so long, so wide to each side, at least so deep.
bool DeepStrip(const Vec3& start, const Vec3& along, float length, float beam, float depth)
{
    I3DEngine* world = gEnv->p3DEngine;
    const Vec3 across(along.y, -along.x, 0);
    const int size = world->GetTerrainSize();
    for (float side : { 0.0f, -beam, beam })
        for (float distance = -10; distance <= length; distance += 10)
        {
            Vec3 at = start + along * distance + across * side;
            if (at.x < 50 || at.y < 50 || at.x > size - 50 || at.y > size - 50) return false;
            at.z = world->GetTerrainElevation(at.x, at.y);
            const float water = world->GetWaterLevel(&at);
            if (water < at.z + depth) return false;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, water + 12), Vec3(0, 0, -14), ent_static, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) return false;
        }
    for (float distance = 0; distance <= length; distance += 20)
        if (Forbidden(start + along * distance)) return false;
    return true;
}

// The open sea if there is some near, else a river or a small lake.
bool FindWater(const Vec3& centre, Vec3& start, Vec3& along)
{
    const float sizes[3][4] = { { 30, 120, 10, 3 }, { 15, 70, 6, 2 }, { 10, 40, 4, 1.3f } };   // steps of the search, length, beam, depth
    for (const float* size : sizes)
        for (int ring = 0; ring <= 60; ++ring)
            for (int x = -ring; x <= ring; ++x)
                for (int y = -ring; y <= ring; y += (x == -ring || x == ring || !ring) ? 1 : ring * 2)
                    for (int turn = 0; turn < 8; ++turn)
                    {
                        start = centre + Vec3(x * size[0], y * size[0], 0);
                        along = Matrix33::CreateRotationZ(turn * gf_PI * 0.25f).GetColumn1();
                        if (!DeepStrip(start, along, size[1], size[2], size[3])) continue;
                        start.z = gEnv->p3DEngine->GetWaterLevel(&start);
                        return true;
                    }
    return false;
}

// A boat goes to open water, everything else to flat open ground, as near to where it stands as possible.
// crew: with whoever sits in it, to have an aircraft on the ground again.
// spot: 25 m will do when there are no 100, for what is not going to be driven.
void PlaceVehicle(IVehicle* vehicle, bool crew, bool spot)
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
            if (seat->GetPassenger() && !crew) { CryLogAlways("[SplitTest] place: no, somebody sits in it"); return; }
    const bool boat = !stricmp(kind, "sea");
    Vec3 start, along;
    int room = 100;
    bool found = boat ? FindWater(entity->GetWorldPos(), start, along) : FindFlat(entity->GetWorldPos(), start, along);
    if (!found && spot && !boat) { room = 25; found = FindFlat(entity->GetWorldPos(), start, along, 25); }
    if (!found)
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
    CryLogAlways("[SplitTest] place: ok id=%u type=%s at %.1f,%.1f,%.1f, %d m free towards %.2f,%.2f%s", unsigned(entity->GetId()), kind, start.x, start.y, start.z, room, along.x, along.y,
        hidden ? ", was hidden" : "");
}

// Where a player on foot stands beside a thing, and what they look at. side: 0 right, 1 left, 2 behind, 3 in front, 4 the seat's own side.
// Beside the hull itself, level with the seat if there is one: the box holds rotors and wings, its edge can be far from every door.
Vec3 BesidePoint(IEntity* entity, int side, float gap, Vec3& middle, bool& swims, int seatId = 0)
{
    AABB box;
    entity->GetLocalBounds(box);
    const Matrix34 tm = entity->GetWorldTM();
    Vec3 centre = box.GetCenter();
    IVehicle* vehicle = seatId > 0 ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatById(TVehicleSeatId(seatId)) : nullptr;
    if (IVehicleHelper* sits = seat ? seat->GetSitHelper() : nullptr) centre = sits->GetVehicleTM().GetTranslation();
    if (side == 4) side = centre.x >= box.GetCenter().x ? 0 : 1;
    Vec3 at = centre, out(ZERO);
    if (side == 0) { at.x = box.max.x; out.x = 1; } else if (side == 1) { at.x = box.min.x; out.x = -1; }
    else if (side == 2) { at.y = box.min.y; out.y = -1; } else { at.y = box.max.y; out.y = 1; }
    if (vehicle && entity->GetPhysics())
    {
        ray_hit hull;
        const Vec3 from = tm.TransformPoint(at + out), to = tm.TransformPoint(centre);
        if (gEnv->pPhysicalWorld->RayTraceEntity(entity->GetPhysics(), from, to - from, &hull)) at = tm.GetInverted().TransformPoint(hull.pt);
    }
    at += out * gap;
    middle = tm.TransformPoint(centre);
    at = tm.TransformPoint(at);
    const float water = gEnv->p3DEngine->GetWaterLevel(&at);
    ray_hit hit;
    const bool floor = Solid(at + Vec3(0, 0, 2), Vec3(0, 0, -12), hit);
    swims = !floor || hit.pt.z < water - 1.3f;
    at.z = swims ? water - 1.0f : hit.pt.z + 0.05f;
    return at;
}

void Beside(CActor* player, IEntity* entity, int side, float gap, int seat)
{
    if (player->GetLinkedVehicle()) { CryLogAlways("[SplitTest] beside: %s must be on foot", player->GetEntity()->GetName()); return; }
    Vec3 middle;
    bool swims = false;
    Vec3 at = BesidePoint(entity, side, gap, middle, swims, seat);
    // Far off: not out of the mission.
    for (int other = 0; gap > 10 && Forbidden(at) && other < 4; ++other) at = BesidePoint(entity, side = other, gap, middle, swims, seat);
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
        else if (CCoopRevive::Downed(it->first)) why = "the player is down";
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

// The vehicle itself above the head or within a hand's breadth of the body; 2 = only under the feet (a small boat's deck).
int Touches(IVehicle* vehicle, const Vec3& at)
{
    IPhysicalEntity* physics = vehicle->GetEntity()->GetPhysics();
    if (!physics) return 0;
    ray_hit hit;
    const Vec3 chest = at + Vec3(0, 0, 0.9f);
    for (const Vec3& way : { Vec3(0, 0, 1.0f), Vec3(0.25f, 0, 0), Vec3(-0.25f, 0, 0), Vec3(0, 0.25f, 0), Vec3(0, -0.25f, 0) })
        if (gEnv->pPhysicalWorld->RayTraceEntity(physics, chest, way, &hit)) return 1;
    return gEnv->pPhysicalWorld->RayTraceEntity(physics, chest, Vec3(0, 0, -1.3f), &hit) ? 2 : 0;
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
    CryLogAlways("[SplitTest] STANDS %s health=%d invehicle=%d inside=%d away=%.1f above=%.1f overterrain=%.1f underwater=%.1f touches=%d", player->GetEntity()->GetName(), player->GetHealth(),
        player->GetLinkedVehicle() ? 1 : 0, inside ? 1 : 0, own.GetDistance(near_), floor ? at.z - hit.pt.z : 99.0f, at.z - ground, gEnv->p3DEngine->GetWaterLevel(&at) - at.z, Touches(vehicle, at));
}

// Real hits at the engine, until about a third of it is gone.
void Hurt(IVehicle* vehicle)
{
    IVehicleComponent* engine = vehicle->GetComponent("Engine");
    if (!engine) engine = vehicle->GetComponent("engine");
    int hits = 0;
    if (engine)
        for (const float damage = max(1.0f, engine->GetMaxDamage() * 0.05f); hits < 20 && engine->GetDamageRatio() < 0.3f && !vehicle->IsDestroyed(); ++hits)
            vehicle->OnHit(vehicle->GetEntityId(), 0, damage, vehicle->GetEntity()->GetWorldTM().TransformPoint(engine->GetBounds().GetCenter()), 1.0f, "normal", false);
    IVehicleMovement* movement = vehicle->GetMovement();
    CryLogAlways("[SplitTest] hurt: id=%u hits=%d engine=%.2f movement=%.2f vehicle=%.2f", unsigned(vehicle->GetEntityId()), hits, engine ? engine->GetDamageRatio() : -1.0f,
        movement ? movement->GetDamageRatio() : -1.0f, vehicle->GetDamageRatio());
}

void Wreck(IVehicle* vehicle)
{
    // A hit counts for the parts it reaches, and a vehicle's own place can lie outside all of them (under the hull).
    // Then in its middle, and then as an explosion around it. Which one did it is part of the answer.
    AABB box;
    vehicle->GetEntity()->GetWorldBounds(box);
    const Vec3 middle = box.GetCenter();
    const float before = vehicle->GetDamageRatio(), reach = box.GetRadius();
    int way = 0;
    for (; way < 3 && !vehicle->IsDestroyed(); ++way)
        for (int i = 0; i < 5 && !vehicle->IsDestroyed(); ++i)
            vehicle->OnHit(vehicle->GetEntityId(), 0, 10000, way ? middle : vehicle->GetEntity()->GetWorldPos(), way == 2 ? reach : 0, way == 2 ? "frag" : "normal", way == 2);
    // Every part that can take damage by itself: a hit in the middle of a long hull does not reach them all (test176: a tank stopped at 0.83).
    for (; way == 3 && !vehicle->IsDestroyed(); ++way)
        for (int i = 0; i < vehicle->GetComponentCount() && !vehicle->IsDestroyed(); ++i)
            if (IVehicleComponent* part = vehicle->GetComponent(i))
                for (const char* kind : { "normal", "frag", "law_rocket", "C4" })
                    if (!vehicle->IsDestroyed())
                        vehicle->OnHit(vehicle->GetEntityId(), 0, 10000, vehicle->GetEntity()->GetWorldTM().TransformPoint(part->GetBounds().GetCenter()), stricmp(kind, "normal") ? 1.0f : 0.0f, kind, stricmp(kind, "normal") != 0);
    CryLogAlways("[SplitTest] wreck: id=%u destroyed=%d way=%d damage=%.2f before=%.2f", unsigned(vehicle->GetEntityId()), vehicle->IsDestroyed() ? 1 : 0, way, vehicle->GetDamageRatio(), before);
    if (vehicle->IsDestroyed()) return;
    for (int i = 0; i < vehicle->GetComponentCount(); ++i)
        if (IVehicleComponent* part = vehicle->GetComponent(i))
            CryLogAlways("[SplitTest] wreck: part %s damage=%.2f of %.0f", part->GetComponentName(), part->GetDamageRatio(), part->GetMaxDamage());
    // What the level says about it: the reason, if it was made that way.
    SmartScriptTable properties;
    IScriptTable* table = vehicle->GetEntity()->GetScriptTable();
    if (!table || !table->GetValue("Properties", properties)) return;
    string text;
    IScriptTable::Iterator at = properties->BeginIteration();
    while (properties->MoveNext(at))
    {
        string one;
        if (!at.sKey) continue;
        if (at.value.type == ANY_TNUMBER) one.Format(" %s=%g", at.sKey, at.value.number);
        else if (at.value.type == ANY_TBOOLEAN) one.Format(" %s=%d", at.sKey, at.value.b ? 1 : 0);
        else if (at.value.type == ANY_TSTRING && at.value.str && *at.value.str) one.Format(" %s=%.40s", at.sKey, at.value.str);
        text += one;
    }
    properties->EndIteration(at);
    CryLogAlways("[SplitTest] wreck: %s (%s) cannot be destroyed. Its properties:%s", vehicle->GetEntity()->GetName(), vehicle->GetEntity()->GetClass()->GetName(), text.c_str());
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

// Every area of the mission's edge as its own script has it now (the properties alone don't tell: the story switches them), and whether
// the player is inside. ForbiddenArea.lua keeps its own list of who is in; somebody missing there is hurt although they are in the right place.
const char EdgeScript[] = R"lua(
for i, area in pairs(System.GetEntitiesByClass("ForbiddenArea") or {}) do
    local text = "";
    local add = function(prefix, some)
        for key, value in pairs(some) do
            local kind = type(value);
            if kind == "number" or kind == "boolean" or kind == "string" then text = text.." "..prefix..tostring(key).."="..tostring(value); end;
        end;
    end;
    add("", area);
    add("property.", area.Properties or {});
    for key, value in pairs(area) do
        if type(value) == "table" and key ~= "Properties" and key ~= "Server" and key ~= "Client" and key ~= "Editor" then
            for name, one in pairs(value) do
                local entity = type(one) == "userdata" and System.GetEntity(one) or nil;
                if entity then text = text.." "..tostring(key).."["..tostring(name).."]="..entity:GetName(); end;
            end;
        end;
    end;
    System.LogAlways("[SplitTest] EDGE script "..area:GetName()..text);
end;
)lua";

void Edge(CActor* player)
{
    const Vec3 at = player->GetEntity()->GetWorldPos();
    int count = 0;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        if (stricmp(entity->GetClass()->GetName(), "ForbiddenArea")) continue;
        ++count;
        CryLogAlways("[SplitTest] EDGE %s player=%s within=%d", entity->GetName(), player->GetEntity()->GetName(), WithinEdge(entity, at));
    }
    gEnv->pScriptSystem->ExecuteBuffer(EdgeScript, strlen(EdgeScript));
    CryLogAlways("[SplitTest] EDGE areas=%d %s at %.1f,%.1f,%.1f forbidden=%d", count, player->GetEntity()->GetName(), at.x, at.y, at.z, Forbidden(at) ? 1 : 0);
}

// False = not one of these commands.
bool VehicleCommand(const char* verb, const char* a, const char* b, const char* c, const char* d, const char* e)
{
    if (!stricmp(verb, "safe") && *a)
    {
        const bool edge = !stricmp(a, "edge"), safe = edge || atoi(a) != 0;
        gEnv->pScriptSystem->SetGlobalValue("SplitTestSafe", safe);   // read by HitScript
        gEnv->pScriptSystem->SetGlobalValue("SplitTestEdge", edge);
        CryLogAlways("[SplitTest] safe: enemies %s players, the edge of the mission %s", safe ? "do not hurt" : "hurt", safe && !edge ? "does not" : "does");
        return true;
    }
    if (!stricmp(verb, "edge") && *a) { if (CActor* actor = PlayerArg(a)) Edge(actor); return true; }
    if (!stricmp(verb, "vehicles")) { ListVehicles(); return true; }
    if (!stricmp(verb, "place") && *a) { if (IVehicle* vehicle = VehicleArg(a)) PlaceVehicle(vehicle, !stricmp(b, "crew"), !stricmp(b, "spot")); return true; }
    if (!stricmp(verb, "hurt") && *a) { if (IVehicle* vehicle = VehicleArg(a)) Hurt(vehicle); return true; }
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
    if (beside) { if (IEntity* entity = ThingArg(b)) Beside(player, entity, atoi(c), *d ? float(atof(d)) : 1.0f, atoi(e)); return true; }
    IVehicle* vehicle = VehicleArg(b);
    if (vehicle && stands) Stands(player, vehicle);
    if (vehicle && seat)
    {
        const SSeating wish = { vehicle->GetEntityId(), TVehicleSeatId(atoi(c)), 0, 0 };
        g_seating[player->GetEntityId()] = wish;
    }
    return true;
}
