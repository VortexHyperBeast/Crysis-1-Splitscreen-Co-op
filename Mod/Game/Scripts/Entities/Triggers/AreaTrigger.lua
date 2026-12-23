-- Original script copyright Crytek GmbH (CryENGINE 2 Mod SDK Limited License; NOT MIT).
-- See LICENSE-CryENGINE2-SDK.txt and THIRD_PARTY.md for license terms.
----------------------------------------------------------------------------
--
-- Description :		Area trigger
--
-- Create by Marcok :	09 May 2005
-- Adapted for CrysisCoop: on the server any player counts as the local one, and
-- the trigger stays occupied until the last of them has left.
--
----------------------------------------------------------------------------
AreaTrigger = {
	type = "Trigger",

	Properties = {
		bEnabled=1,
		bTriggerOnce=0,
		bOnlyPlayers=0,   -- only Players (SP or MP)
		bOnlyLocalPlayer=0, -- only Local Player should trigger it
		ScriptCommand="",
		species = -1,
		bInVehicleOnly = 0,
		bCoopTeam = 0, -- set by the generator: it shuts the way behind the player
		bCoopViewer = 0, -- set by the generator: it switches the viewer's weather, so a client counts its own player
	},

	States = { "Empty", "Occupied" },

	Editor={
		Model="Editor/Objects/T.cgf",
		Icon="AreaTrigger.bmp",
		ShowBounds = 1,
	},

	-- Who triggered me.
	Who=nil,
	Enabled=1,
	Entered=0,
	triggeredIn=0,
	triggeredOut=0,
}

-- The headless server has no local actor; clients run no level graphs.
function AreaTrigger:CoopAccepts(player)
	if (g_gameRules and g_gameRules.coopHold) then
		return false;
	end
	if (self.Properties.bCoopViewer == 1 and not CryAction.IsServer()) then
		return g_localActor ~= nil and player == g_localActor;
	end
	if (self.Properties.bOnlyLocalPlayer == 0) then
		return true;
	end
	if (g_localActor) then
		return player == g_localActor;
	end
	return player.actor ~= nil and player.actor:IsPlayer();
end

-- The engine also sends the server's Empty/Occupied script state to clients.
-- A viewer's screen follows its own area events, independently of that state:
-- another player entering must not start it, or consume this player's Leave.
function AreaTrigger:CoopViewer()
	return self.Properties.bCoopViewer == 1 and not CryAction.IsServer();
end

function AreaTrigger:CoopViewerArea(player, inside)
	if (player == nil or player ~= g_localActor) then return end
	self:CoopTrack(player, inside);
	if (self.Enabled ~= 1 or not self:CoopAccepts(player)) then return end
	if (self.Properties.bInVehicleOnly ~= 0 and player.vehicleId == nil) then return end
	if (inside and not self.coopViewerInside) then
		self.coopViewerInside = true;
		self.Who = player;
		if (self.Properties.bTriggerOnce ~= 1 or self.triggeredIn ~= 1) then
			self.triggeredIn = 1;
			self:Event_Enter(player);
			if (self.Properties.ScriptCommand and self.Properties.ScriptCommand ~= "") then
				local f = loadstring(self.Properties.ScriptCommand);
				if (f ~= nil) then f() end
			end
		end
	elseif (not inside and self.coopViewerInside) then
		self.coopViewerInside = false;
		if (self.Properties.bTriggerOnce ~= 1 or self.triggeredOut ~= 1) then
			self.triggeredOut = 1;
			self:Event_Leave(player);
		end
		self.Who = nil;
		self.Entered = 0;
	end
end

-- On the server a spectator (the start hold's view) or a dead player is not in
-- the level. It enters once revived if it is still in the area.
function AreaTrigger:CoopAbsent(player)
	local mp = System.IsMultiplayer();
	local actor = player and player.actor;
	if (not (mp and mp~=0 and CryAction.IsServer()) or actor == nil or not actor:IsPlayer()) then
		return false;
	end
	if (actor:GetSpectatorMode() ~= 0 or actor:GetHealth() <= 0) then
		self.coopLate = self.coopLate or {};
		self.coopLate[player.id] = true;
		self:Activate(1);
		return true;
	end
	return false;
end

-- A team gate (Awakening's escape lift) is occupied while every living player is
-- in it, and left as soon as one of them leaves. Others than players do not count.
function AreaTrigger:CoopTeamGate()
	local mp = System.IsMultiplayer();
	return self.Properties.bCoopTeam == 1 and mp and mp~=0 and CryAction.IsServer();
end

function AreaTrigger:CoopTeamIn()
	local any = false;
	for _,player in ipairs(System.GetEntitiesByClass("Player") or {}) do
		local actor = player.actor;
		if (actor and actor:GetSpectatorMode() == 0 and actor:GetHealth() > 0) then
			if (not self.Present[player.id]) then return false end
			any = true;
		end
	end
	return any;
end

local function CoopUpdateLate(self)
	if (self:CoopTeamGate() and self.coopTeamWaits) then
		if (not next(self.Present) or self:GetState() ~= "Empty" or self.Enabled ~= 1) then
			self.coopTeamWaits = nil;
		elseif (self:CoopTeamIn()) then
			self.coopTeamWaits = nil;
			for id in pairs(self.Present) do
				local player = System.GetEntity(id);
				if (player) then
					AreaTrigger.Empty.OnEnterArea(self, player);
					break;
				end
			end
		end
	end
	local late = self.coopLate;
	if (late) then
		for id in pairs(late) do
			local player = System.GetEntity(id);
			if (not player or not self.Present[id]) then
				late[id] = nil;
			elseif (player.actor:GetSpectatorMode() == 0 and player.actor:GetHealth() > 0) then
				late[id] = nil;
				System.LogAlways("[CrysisCoop] FLOW trigger enters name="..self:GetName().." player="..player:GetName());
				local state = self[self:GetState()];
				if (state and state.OnEnterArea) then state.OnEnterArea(self, player) end
			end
		end
		if (next(late) == nil) then self.coopLate = nil end
	end
	if (not self.coopLate and not self.coopTeamWaits) then self:Activate(0) end
end

-- Players in the area even while a hold refuses them; CoopEnterPresent reads it.
function AreaTrigger:CoopTrack(player, inside)
	if (player and player.actor and player.actor:IsPlayer()) then
		self.Present[player.id] = inside or nil;
		if (not inside and self.coopLate) then self.coopLate[player.id] = nil end
	end
end

-- The server enters this for the team after the opening, which the hold kept out.
-- Those already in the area occupy it, so their leaving sends Leave as in the source.
-- Returns false when nobody is there; the server then calls CoopLeaveIfEmpty a
-- moment later, since a Leave in the same frame reaches the graph before Enter.
function AreaTrigger:CoopEnterPresent()
	local inside, who = {}, nil;
	for id in pairs(self.Present) do
		local player = System.GetEntity(id);
		if (player) then
			inside[id] = true;
			who = who or player;
		end
	end
	System.LogAlways("[CrysisCoop] FLOW enter trigger="..self:GetName().." by="..(who and who:GetName() or "team"));
	if (who and self.Enabled == 1 and self.Who == nil) then
		self.Who = who;
		self.Inside = inside;
		self:GotoState("Occupied");
		return true;
	end
	self:Event_Enter();
	return false;
end

-- A chosen start places the team during the hold; the areas it stands in are
-- entered as if the team had walked in.
function AreaTrigger:CoopEnterIfPresent()
	if (next(self.Present) and self.Enabled == 1 and self.Who == nil) then
		self:CoopEnterPresent();
	end
end

-- A player's game crashed or left while the player stood in the area: nobody reports
-- them leaving, and the trigger would stay occupied for the rest of the level.
function AreaTrigger:CoopForgetGone()
	for id in pairs(self.Present) do
		if (not System.GetEntity(id)) then self.Present[id] = nil end
	end
	if (self:GetState() ~= "Occupied") then return end
	local gone = false;
	for id in pairs(self.Inside) do
		if (not System.GetEntity(id)) then
			self.Inside[id] = nil;
			gone = true;
		end
	end
	if (not gone or next(self.Inside) ~= nil or self.Enabled ~= 1) then return end
	System.LogAlways("[CrysisCoop] FLOW leave trigger="..self:GetName().." by=a player who is gone");
	if (self.Properties.bTriggerOnce ~= 1 or self.triggeredOut ~= 1) then
		self.triggeredOut = 1;
		self:Event_Leave();
	end
	self:GotoState("Empty");
end

-- Unless a player has walked in meanwhile and occupies it.
function AreaTrigger:CoopLeaveIfEmpty()
	if (self.Who == nil) then
		self:Event_Leave();
	end
end

function AreaTrigger:OnPropertyChange()
	self.Enabled = self.Properties.bEnabled;
	self.Inside = {};
	self.Present = {};
	self.Who = nil;
	self.Entered = 0;
	self.triggeredIn = 0;
	self.triggeredOut = 0;
	self.coopViewerInside = false;
	self:GotoState( "Empty" );
end

function AreaTrigger:OnInit()
	self:Activate(0);
	self:OnPropertyChange();
end

function AreaTrigger:OnSave(props)
	props.Who = self.Who
	props.Enabled = self.Enabled	
	props.triggeredIn = self.triggeredIn
	props.triggeredOut = self.triggeredOut	
end

function AreaTrigger:OnLoad(props)
	self.Who = props.Who	
	self.Enabled = props.Enabled	
	self.triggeredIn = props.triggeredIn
	self.triggeredOut = props.triggeredOut
end

function AreaTrigger:OnReset()
	self:OnPropertyChange();
end

function AreaTrigger:OnShutDown()
end

function AreaTrigger:Event_Enter( sender )
	-- A client's own scene drives its client-only graphs through these.
	if (sender == nil and not CryAction.IsServer()) then
		System.LogAlways("[CrysisCoop] FLOW scene trigger name="..self:GetName().." enabled="..tostring(self.Enabled));
	end
	if (self.Enabled ~= 1) then
		return	
	end
	
	self.Entered = 1;
	if(sender~=nil)then
		if(self.Properties.species ~= -1 ) then 
			local senderSpecies;
			local bIsLeader;
			if (sender and sender.actor) then
				if( sender.actor:IsPlayer()) then
					senderSpecies = 0;
					bIsLeader = true;
				elseif(sender.Properties and sender.Properties.species) then
					senderSpecies = sender.Properties.species;
					if(sender.AI) then 
						bIsLeader = sender.AI.bIsLeader;
					end
				end
				-- only the leader triggers this
				if(bIsLeader) then 
					g_SignalData.iValue = senderSpecies;
					if(senderSpecies ~= self.Properties.species) then
						AI.Signal(SIGNALFILTER_LEADER,1,"OnEnterEnemyArea",sender.id,g_SignalData);
					else
						AI.Signal(SIGNALFILTER_LEADER,1,"OnEnterFriendlyArea",sender.id,g_SignalData);
					end
				end
			end	
		end
	end
	BroadcastEvent( self,"Enter" );
end

function AreaTrigger:Event_Leave( sender )
	if (self.Enabled ~= 1) then
		return
	end
	
	if(self.Properties.species ~= -1 ) then 
		local senderSpecies;
		local bIsLeader;
		if (sender and sender.actor) then
			if( sender.actor:IsPlayer()) then
				senderSpecies = 0;
				bIsLeader = true;
			elseif(sender.Properties and sender.Properties.species) then
				senderSpecies = sender.Properties.species;
				if(sender.AI) then 
					bIsLeader = sender.AI.bIsLeader;
				end
			end
			-- only the leader triggers this
			if(bIsLeader) then
				g_SignalData.iValue = senderSpecies;
				if( senderSpecies ~= self.Properties.species) then
					AI.Signal(SIGNALFILTER_LEADER,1,"OnLeaveEnemyArea",sender.id,g_SignalData);
				else
					AI.Signal(SIGNALFILTER_LEADER,1,"OnLeaveFriendlyArea",sender.id,g_SignalData);
				end
			end
		end	
	end

	BroadcastEvent( self,"Leave" );
end

function AreaTrigger:Event_Enable( sender )
	self.Enabled = 1;
	BroadcastEvent( self,"Enable" );
end

function AreaTrigger:Event_Disable( sender )
	self.Enabled = 0;
	self:GotoState( "Empty" );
	BroadcastEvent( self,"Disable" );
end

-------------------------------------------------------------------------------
-- Empty State ----------------------------------------------------------------
-------------------------------------------------------------------------------
AreaTrigger.Empty =
{
	OnBeginState = function( self )	  
		self.Who = nil;
		self.Entered = 0;
	end,

	OnEndState = function( self )
	end,

	OnLeaveArea = function( self,player,areaId )
		self:CoopTrack(player, false);
	end,

	OnEnterArea = function( self,player,areaId )
		self:CoopTrack(player, true);
		if (self:CoopAbsent(player)) then
			return
		end
		-- Ignore if disabled.
		if (self.Enabled ~= 1) then
			return
		elseif (self.Properties.bInVehicleOnly ~= 0 and (player and player.vehicleId==nil and (g_localActor==nil or g_localActor.vehicleId==nil))) then
			return;	
		end
			
		if (self.Properties.bOnlyPlayers ~= 0 and player.type ~= "Player") then
			return;
		end
		
		if (not self:CoopAccepts(player)) then
			return;
		end

		if (self:CoopTeamGate()) then
			if (not (player.actor and player.actor:IsPlayer())) then
				return;
			end
			if (not self:CoopTeamIn()) then
				if (not self.coopTeamWaits) then
					System.LogAlways("[CrysisCoop] FLOW trigger waits name="..self:GetName().." player="..player:GetName().." team=1");
				end
				self.coopTeamWaits = true;
				self:Activate(1);
				return;
			end
		end

		if (self.Who==nil) then
			self.Who = player;
			self.Inside = { [player.id] = true };
			if (g_gameRules and player.actor and player.actor:IsPlayer()) then
				g_gameRules.coopLastEnter = player.id;
			end
			System.LogAlways("[CrysisCoop] FLOW enter trigger="..self:GetName().." by="..player:GetName());
			self:GotoState( "Occupied" );
		end
	end,
}

-------------------------------------------------------------------------------
-- Occupied State -------------------------------------------------------------
-------------------------------------------------------------------------------
AreaTrigger.Occupied =
{
	OnBeginState = function( self )	  
		--if has already been triggered and bTriggerOnce is 1 skip the event
		if((self.Properties.bTriggerOnce==1) and self.triggeredIn==1)then
			self.Entered = 1;
			return
		end
		self.triggeredIn=1;
		self:Event_Enter(self.Who);

		if(self.Properties.ScriptCommand and self.Properties.ScriptCommand~="")then
			local f = loadstring(self.Properties.ScriptCommand);
			if (f~=nil) then
				f();
			end
		end
	end,

	OnEndState = function( self )
	end,

	OnEnterArea = function( self,player,areaId )
		self:CoopTrack(player, true);
		if (self:CoopAccepts(player) and not self:CoopAbsent(player)) then
			self.Inside[player.id] = true;
		end
	end,

	OnLeaveArea = function( self,player,areaId )
		self:CoopTrack(player, false);
		-- Ignore if disabled.
		if (self.Enabled ~= 1) then
			return
		elseif (self.Properties.bInVehicleOnly ~= 0 and (player and player.vehicleId==nil and (g_localActor==nil or g_localActor.vehicleId==nil))) then
			return;	
		end
		
		if (self.Properties.bOnlyPlayers ~= 0 and player.type ~= "Player") then
			return;
		end
		
		if (not self:CoopAccepts(player)) then
			return;
		end

		self.Inside[player.id] = nil;
		if (self:CoopTeamGate() and player.actor and player.actor:IsPlayer()) then
			self.Inside = {};
			self.coopTeamWaits = next(self.Present) ~= nil or nil;
			if (self.coopTeamWaits) then self:Activate(1) end
		end
		if (next(self.Inside) ~= nil) then
			return;
		end
		System.LogAlways("[CrysisCoop] FLOW leave trigger="..self:GetName().." by="..player:GetName());

		if((self.Properties.bTriggerOnce~=1) or self.triggeredOut~=1)then
			self.triggeredOut=1;
			self:Event_Leave( self.Who );
		end
		
		self.triggeredOut=1;
		self:GotoState("Empty");
	end,
}

AreaTrigger.Empty.OnUpdate = CoopUpdateLate;
AreaTrigger.Occupied.OnUpdate = CoopUpdateLate;

for _,name in ipairs({"Empty", "Occupied"}) do
	local state = AreaTrigger[name];
	local begin, enter, leave = state.OnBeginState, state.OnEnterArea, state.OnLeaveArea;
	state.OnBeginState = function(self)
		if (not self:CoopViewer()) then begin(self) end
	end;
	state.OnEnterArea = function(self, player, areaId)
		if (self:CoopViewer()) then self:CoopViewerArea(player, true)
		else enter(self, player, areaId) end
	end;
	state.OnLeaveArea = function(self, player, areaId)
		if (self:CoopViewer()) then self:CoopViewerArea(player, false)
		else leave(self, player, areaId) end
	end;
end

AreaTrigger.FlowEvents =
{
	Inputs =
	{
		Disable = { AreaTrigger.Event_Disable, "bool" },
		Enable = { AreaTrigger.Event_Enable, "bool" },
		Enter = { AreaTrigger.Event_Enter, "bool" },
		Leave = { AreaTrigger.Event_Leave, "bool" },
	},
	Outputs =
	{
		Disable = "bool",
		Enable = "bool",
		Enter = "bool",
		Leave = "bool",
	},
}
