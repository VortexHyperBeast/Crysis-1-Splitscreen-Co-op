	// Split-screen pad: B held for 0.5 s lies down (or stands up when already prone), if the player has both on one button.
	if (SplitControls::PronesOnCrouch() && s_padStanceSince >= 0.0f && gEnv->pTimer->GetAsyncTime().GetSeconds() - s_padStanceSince > 0.5f)
	{
		s_padStanceSince = -1.0f;
		if (s_padStanceAtPress == 2)
			m_actions &= ~(ACTION_PRONE | ACTION_CROUCH);
		else
		{
			m_actions &= ~(ACTION_PRONE | ACTION_CROUCH);
			OnActionProne(m_pPlayer->GetEntityId(), g_pGame->Actions().prone, eAAM_OnPress, 1.0f);
			if (!(m_actions & ACTION_PRONE))
				m_actions |= ACTION_CROUCH; // no prone here (weapon, zero-g, air): stay crouched
		}
		CryLogAlways("[SplitScreen] Pad B hold: prone=%d", (m_actions & ACTION_PRONE) ? 1 : 0);
	}

	// Split-screen pad: a stick-click sprint ends when the stick is let go.
	if (s_padSprinting && (m_xi_deltaMovement.len2() < 0.04f || m_pPlayer->GetLinkedVehicle()))
	{
		s_padSprinting = false;
		OnActionSprint(m_pPlayer->GetEntityId(), g_pGame->Actions().sprint, eAAM_OnRelease, 0.0f);
	}

