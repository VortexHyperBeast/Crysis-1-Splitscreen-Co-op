// Included by SplitTest.cpp. What breaks a vehicle: every loss of its engine or body, on the server and in every window, with the
// place, the ground, the water and the last knocks and hits before it ("[SplitTest] CAR").
namespace
{
struct CarWatch
{
    float engine = -1, body = 0, top = 0, topAt = 0, wet = 0, placed = -1000;
    Vec3 pos = Vec3(ZERO);
    string knock, hit;
    float knockAt = -1000, knockPower = 0, hitAt = -1000;
};
std::map<EntityId, CarWatch> g_cars;

string Ago(const string& what, float at, float now)
{
    string text;
    if (now - at > 5) return "none in 5 s";
    text.Format("%s, %.1f s before", what.c_str(), now - at);
    return text;
}

}

// What UpdateCars had as this engine's damage last; -1: never looked at it.
float SplitTest::CarSeen(EntityId vehicle)
{
    const auto found = g_cars.find(vehicle);
    return found == g_cars.end() ? -1 : found->second.engine;
}

// From CVehicleMovementBase::SetDamage itself (cmake/PatchVehicleMovement.cmake): no way past it but a reset or a load.
// Water adds a little every frame: a line for each tenth.
void CoopEngineDamage(IVehicle* vehicle, float before, float after, bool fatal)
{
    if (!SplitTest::Enabled() || !vehicle || after <= before || (int(after * 10) == int(before * 10) && after < 1)) return;
    const Vec3 pos = vehicle->GetEntity()->GetWorldPos();
    CryLogAlways("[SplitTest] CAR %s engine damage set: %.2f->%.2f fatal=%d body=%.2f destroyed=%d submerged=%.2f of %.2f pos=%.1f,%.1f,%.1f", vehicle->GetEntity()->GetName(), before, after, fatal ? 1 : 0,
        vehicle->GetDamageRatio(), vehicle->IsDestroyed() ? 1 : 0, vehicle->GetStatus().submergedRatio, vehicle->GetDamageParams().submergedRatioMax, pos.x, pos.y, pos.z);
}

void SplitTest::UpdateCars()
{
    if (!Enabled()) return;
    static float s_next = 0;
    const float now = gEnv->pTimer->GetCurrTime();
    if (now < s_next && s_next - now < 1) return;
    if (fabsf(now - s_next) > 3) g_cars.clear();   // another level, or a long load
    s_next = now + 0.1f;
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        IVehicleMovement* movement = vehicle->GetMovement();
        if (!movement) continue;
        CarWatch& car = g_cars[entity->GetId()];
        const Vec3 pos = entity->GetWorldPos();
        const float engine = movement->GetDamageRatio(), body = vehicle->GetDamageRatio();
        pe_status_dynamics motion;
        const bool moves = entity->GetPhysics() && entity->GetPhysics()->GetStatus(&motion);
        const float speed = moves ? motion.v.GetLength() : 0;
        // 10 m in a tenth of a second = 360 km/h: put there, not driven.
        if (car.engine >= 0 && pos.GetDistance(car.pos) > 10 + speed * 0.5f) car.placed = now;
        car.pos = pos;
        if (speed >= car.top || now - car.topAt > 2) { car.top = speed; car.topAt = now; }
        const float wet = vehicle->GetStatus().submergedRatio;
        const bool worse = car.engine >= 0 && (engine > car.engine + 0.09f || body > car.body + 0.09f || (engine >= 1 && car.engine < 1));
        if (car.engine < 0 && (engine > 0 || body > 0))
            CryLogAlways("[SplitTest] CAR %s already damaged when first seen: engine %.2f body %.2f pos=%.1f,%.1f,%.1f hidden=%d", entity->GetName(), engine, body, pos.x, pos.y, pos.z, entity->IsHidden() ? 1 : 0);
        const bool enters = car.engine >= 0 && wet > 0.3f && car.wet <= 0.3f;
        if (worse || enters)
        {
            string placed = "no";
            if (now - car.placed < 30) placed.Format("%.1f s before", now - car.placed);
            IVehicleSeat* seat = vehicle->GetSeatById(1);
            CryLogAlways("[SplitTest] CAR %s %s: engine %.2f->%.2f body %.2f->%.2f destroyed=%d pos=%.1f,%.1f,%.1f overground=%.1f waterdepth=%.1f submerged=%.2f of %.2f "
                "slope=%.0f speed=%.1f top=%.1f contacts=%d driver=%d moved=%s; knock: %s; hit: %s", entity->GetName(), worse ? engine >= 1 && car.engine < 1 ? "ENGINE BROKEN" : "damaged" : "in the water",
                car.engine, engine, car.body, body, vehicle->IsDestroyed() ? 1 : 0, pos.x, pos.y, pos.z, pos.z - gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y),
                max(0.0f, gEnv->p3DEngine->GetWaterLevel(&pos) - gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y)), wet, vehicle->GetDamageParams().submergedRatioMax,
                RAD2DEG(acos_tpl(clamp_tpl(entity->GetWorldTM().GetColumn2().z, -1.0f, 1.0f))), speed, car.top, movement->GetWheelContacts(), seat && seat->GetPassenger() ? 1 : 0,
                placed.c_str(), Ago(car.knock, car.knockAt, now).c_str(), Ago(car.hit, car.hitAt, now).c_str());
        }
        car.wet = wet;
        // Water breaks it little by little: the next line only after a tenth more.
        if (worse || engine < car.engine || body < car.body || car.engine < 0) { car.engine = engine; car.body = body; }
    }
}

void SplitTest::CarKnock(const IGameRules::SGameCollision& event)
{
    if (!Enabled() || !event.pCollision) return;
    const float now = gEnv->pTimer->GetCurrTime();
    for (int side = 0; side < 2; ++side)
    {
        IEntity* entity = side ? event.pTrgEntity : event.pSrcEntity;
        IEntity* other = side ? event.pSrcEntity : event.pTrgEntity;
        IVehicle* vehicle = entity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
        if (!vehicle || entity == other) continue;
        const EventPhysCollision& hit = *event.pCollision;
        const float power = (hit.vloc[0] - hit.vloc[1]).GetLength();
        CarWatch& car = g_cars[entity->GetId()];
        if (power < 1 || (now - car.knockAt < 2 && power < car.knockPower)) continue;   // the hardest of the last 2 s
        ISurfaceType* surface = gEnv->p3DEngine->GetMaterialManager()->GetSurfaceTypeManager()->GetSurfaceType(hit.idmat[side ? 0 : 1]);
        car.knockAt = now;
        car.knockPower = power;
        car.knock.Format("%s (%s) at %.1f m/s, upwards %.1f", other ? other->GetName() : "ground, tree or building", surface ? surface->GetName() : "?", power, fabsf(hit.n.z));
    }
}

void SplitTest::CarHit(const HitInfo& hit, const char* type)
{
    if (Enabled() && g_shooter && hit.targetId == g_shooter && hit.damage > 0)
    {
        IEntity* by = gEnv->pEntitySystem->GetEntity(hit.shooterId);
        CryLogAlways("[SplitTest] enemy hit by %s: %s, damage %.1f", by ? by->GetName() : "nobody", type ? type : "?", hit.damage);
    }
    if (!Enabled() || hit.damage <= 0 || !g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(hit.targetId)) return;
    IEntity* shooter = gEnv->pEntitySystem->GetEntity(hit.shooterId);
    CarWatch& car = g_cars[hit.targetId];
    car.hitAt = gEnv->pTimer->GetCurrTime();
    car.hit.Format("%s by %s, damage %.1f", type ? type : "?", shooter ? shooter->GetName() : "nobody", hit.damage);
}
