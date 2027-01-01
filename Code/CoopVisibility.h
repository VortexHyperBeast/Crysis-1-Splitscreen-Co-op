#pragma once
#include <set>
#include <map>
#include <IEntity.h>
#include <ISerialize.h>
#include <IXml.h>
#include <vector>

class CCoopRules;

// The server owns which of the level's entities are shown. The level's graphs,
// scenes and scripts hide and show them there: a boat waits hidden for its crew,
// the plane goes once the team has jumped. An entity's visibility is not part of
// the network stream, so the server sends each change, and a joining client the
// whole state. Players, items and the purely visual entities that live on the
// clients keep their own.
// Destroyable props also carry their final destruction state: native script
// state changes alone do not reliably apply the client geometry and collision.
class CCoopVisibility
{
public:
    struct Params
    {
        enum { MaxEntries = 64 };
        // A snapshot lists hidden or destroyed entities; its last part shows
        // every entity absent from the hidden set.
        enum EKind { eChanges, eSnapshot, eSnapshotEnd };
        uint8 kind = eChanges;
        std::vector<EntityGUID> guids;
        std::vector<bool> hidden;
        std::vector<bool> destroyed;
        void SerializeWith(TSerialize ser);
    };
    static bool Tracked(IEntity* entity);
    void UpdateServer(CCoopRules& rules);
    void SendSnapshot(CCoopRules& rules, int channel);
    void Receive(const Params& params);
    // A client's scene runs behind the server's (it holds its first second while its
    // actors load). A change the client's own scene is about to make waits for that
    // frame, where its animation starts with it: shown earlier, a character stands
    // in its bind pose. The server's state still applies if the scene never gets there.
    void UpdateClient();
private:
    static float SceneKeyAhead(IEntity* entity, bool hide);
    void Apply(IEntity* entity, bool hidden);
    void RestoreChildren(IEntity* parent);
    // Applying a parent's visibility also changes attached children in the engine.
    // Keep each placed child's last applied server state across that operation.
    std::map<EntityGUID, bool> m_clientHidden;
    struct Pending { EntityId id; bool hidden; float due; };
    std::vector<Pending> m_pending;
    void Track(const string& level);
    struct Known { EntityId id; EntityGUID guid; bool hidden, destroyed, breaks; };   // breaks: of the one class that can be destroyed
    std::vector<Known> m_known;
    string m_level;
    std::vector<EntityGUID> m_snapshot;
};

// A scene's track events on a clock of the caller's. A headless server has no
// MovieSystem, yet what a scene hides and shows must change there too.
class CCoopSceneEvents
{
public:
    // Adds the sequence's events with its first frame at `start`. `triggers` also
    // takes the events that drive the scene's graph through its dummy triggers.
    // `report` logs the props it moves (not on each pass of a loop).
    void Add(XmlNodeRef sequence, float start, bool triggers, bool report = true);
    void Update(float now);
    // A scene cut short ends as the clients' movie system ends it, at its last
    // frame: the rest of its Hide and UnHide events and its actors' and vehicles' events still apply.
    void Finish();
    void Clear() { m_events.clear(); m_movers.clear(); }
    // The server: a scene actor the clients stopped drawing comes back into view
    // once anything enables its AI again (a graph's AI:AIEnable, Entity:Enable).
    static void UpdateUndrawn();
private:
    struct Event { float time; EntityId entity; string name; bool actor; };
    static void Fire(const Event& event);
    static bool IsVehicle(EntityId entity);
    std::vector<Event> m_events;
    static std::set<EntityId> s_undrawn;
    // A scene's physical props (Awakening's lift and its doors) move on the server
    // too, where the players' physics runs; the clients' movies move what they see.
    struct Mover
    {
        EntityId entity;
        bool actor = false;
        std::vector<std::pair<float, Vec3>> positions;
        std::vector<std::pair<float, Quat>> rotations;
        // What an actor's tracks last gave: TrackView sets an entity only when
        // its track's value changes, so an AI the scene placed walks off from a
        // held key instead of being pulled back to it every frame. Props are
        // held at their track every frame (gravity, players' pushes).
        Vec3 position = Vec3(ZERO);
        Quat rotation = Quat(IDENTITY);
        bool positioned = false, rotated = false;
    };
    void Move(float now);
    std::vector<Mover> m_movers;
};
