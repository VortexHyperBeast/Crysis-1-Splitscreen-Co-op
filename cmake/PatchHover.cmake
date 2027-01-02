# VTOLs keep the height where their pilot lets go of UP or DOWN (Code/SplitHover.h says why they fell). Uses coop_turret_patch.
# The state sits in members that the SDK declares and never uses; its header stays as it is, GameFactory.cpp includes it too.
set(coop_hover "SplitHover::State{m_relaxPitchTime, m_relaxRollTime, m_xyHelp, m_LastControl, m_isUsingDesiredPitch, m_isOveridingImpulse}")
coop_turret_patch(VehicleMovementVTOL "${coop_mod}/VehicleMovementVTOL.cpp"
    "#include \"GameUtils.h\"\n" "#include \"GameUtils.h\"\n#include \"SplitHover.h\"\n"
    "	m_maxSpeed = 75.0f<semicolon>\n" "	m_maxSpeed = 75.0f<semicolon>\n	SplitHover::Forget(${coop_hover})<semicolon>\n"
    "	m_relaxTimer = 0.0f<semicolon>\n\n	m_soundParamTurn = 0.0f<semicolon>\n"
    "	m_relaxTimer = 0.0f<semicolon>\n	SplitHover::Forget(${coop_hover})<semicolon>\n\n	m_soundParamTurn = 0.0f<semicolon>\n"
    # Also every step of a soldier of the game at the stick, and when the engine stops.
    "	CVehicleMovementHelicopter::ResetActions()<semicolon>\n"
    "	CVehicleMovementHelicopter::ResetActions()<semicolon>\n	SplitHover::Forget(${coop_hover})<semicolon>\n"
    "	if (!CVehicleMovementHelicopter::StartEngine(driverId))\n"
    "	SplitHover::Forget(${coop_hover})<semicolon>\n	if (!CVehicleMovementHelicopter::StartEngine(driverId))\n"
    # Touching the ground: landing stays as it was.
    "	CVehicleMovementHelicopter::OnEvent(event, params)<semicolon>\n"
    "	CVehicleMovementHelicopter::OnEvent(event, params)<semicolon>\n	if (event == eVME_GroundCollision) m_isUsingDesiredPitch = false<semicolon>\n"
    "	float liftActionMax = 1.0f<semicolon>\n"
    "	float liftActionMax = 1.0f<semicolon>\n
	const SplitHover::State hover = ${coop_hover}<semicolon>
	SplitHover::Watch(hover, m_PhysPos.pos.z, m_PhysDyn.v.z, deltaTime)<semicolon>
	IActor* hoverPilot = m_pActorSystem->GetActor(m_actorId)<semicolon>
	const bool hoverFlies = hoverPilot && hoverPilot->GetHealth() > 0 && m_damage < 1.0f && !m_isEngineGoingOff
		&& m_enginePower >= m_enginePowerMax * SplitHover::LeastPower<semicolon>
	const bool hoverOwn = hoverFlies && hoverPilot->IsClient()<semicolon>\n"
    # Near the ceiling UP climbs more and more slowly instead of falling, and DOWN always goes down.
    "			m_liftAction *= mult<semicolon>\n"
    "			if (!hoverOwn)
				m_liftAction *= mult<semicolon>
			else if (m_liftAction > 0.001f && mult < 1.0f)
			{
				hover.climb = SplitHover::CeilingClimb * mult * min(1.0f, m_liftAction)<semicolon>
				m_liftAction = 0.0f<semicolon>
				m_noHoveringTimer = 0.0f<semicolon>
			}\n"
    "				if (m_forwardAction > 0.0f)\n					m_forwardAction *= mult<semicolon>\n"
    "				if (m_forwardAction > 0.0f && !hoverOwn)\n					m_forwardAction *= mult<semicolon>\n"
    "	if (abs(m_liftAction) > 0.001f)\n	{\n		m_liftAction = min("
    "	if (abs(m_liftAction) > 0.001f || m_isTouchingGround)
		hover.known = false<semicolon>
	if (hoverOwn && m_liftAction > 0.001f)
		hover.mode = SplitHover::Rise<semicolon>\n
	if (abs(m_liftAction) > 0.001f)\n	{\n		m_liftAction = min("
    "	else if (!m_isTouchingGround)\n	{\n		if (m_noHoveringTimer <= 0.0f)\n"
    "	else if (!m_isTouchingGround)\n	{\n		if (m_noHoveringTimer <= 0.0f && hoverFlies)
			hover.mode = hoverOwn ? SplitHover::Hold : SplitHover::Follow<semicolon>
		else if (m_noHoveringTimer <= 0.0f)\n"
    # After everything else has given its part: the thrust of a lowered nose must not count any more.
    "	m_workingUpDir.z += 0.45f * m_liftAction<semicolon>\n	m_workingUpDir.NormalizeSafe()<semicolon>\n"
    "	m_workingUpDir.z += 0.45f * m_liftAction<semicolon>\n	m_workingUpDir.NormalizeSafe()<semicolon>\n
	if (m_LastControl != SplitHover::Off)
		m_control.impulse.z = SplitHover::Impulse(${coop_hover}, m_control.impulse.z, m_PhysPos.pos.z, m_PhysDyn.v.z, m_liftAction,
			gravity, GetEnginePower(), m_velDamp * (1.0f - min(m_turbulenceMultMax, m_turbulence)), m_workingUpDir.z * m_engineForce * m_hoveringPower)<semicolon>\n")
