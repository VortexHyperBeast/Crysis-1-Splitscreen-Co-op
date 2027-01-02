	// Who is down can only wait: USE still opened the vehicle beside them, and they bled out in its seat where nobody could help (test199).
	if (activationMode == eAAM_OnPress && (actionId == actions.use || actionId == actions.xi_use) && SplitScreen::Enabled() && SplitScreen::Downed().shown)
		return;
	// Split-screen pad layout: left stick click = sprint, B = crouch (tap) / prone (hold 0.5 s),
	// LB = binoculars, no push-to-talk. The action maps keep their bindings; the buttons of the
	// game's pad tell which one raised an action. That pad is what SplitControls.cpp makes of the
	// player's own buttons, so 0x0040 here is SPRINT, wherever the player has it.
	if (SplitScreen::Enabled() && SplitScreen::Pad() >= 0 && !m_pPlayer->m_stats.spectatorMode)
	{
		const bool press = activationMode == eAAM_OnPress;
		const bool release = activationMode == eAAM_OnRelease;
		if (actionId == actions.crouch && ((press && SplitControls::GamePadDown(0x0040)) || (release && s_padStickDown)))
		{
			// A click starts sprinting; it lasts until the stick is let go or clicked again.
			s_padStickDown = press;
			// Or as the player has set it: while the button is held.
			if (SplitControls::SprintHold())
			{
				s_padSprinting = false;
				if (!pVehicle)
					OnActionSprint(m_pPlayer->GetEntityId(), actions.sprint, activationMode, press ? 1.0f : 0.0f);
			}
			else if (press && !pVehicle)
			{
				s_padSprinting = !s_padSprinting;
				OnActionSprint(m_pPlayer->GetEntityId(), actions.sprint, s_padSprinting ? eAAM_OnPress : eAAM_OnRelease, s_padSprinting ? 1.0f : 0.0f);
			}
			return;
		}
		if (actionId == actions.sprint && ((press && SplitControls::GamePadDown(0x0100)) || (release && s_padBinocularsFromLB)))
		{
			s_padBinocularsFromLB = press;
			CWeapon* pWeapon = m_pPlayer->GetInventory() ? m_pPlayer->GetWeapon(m_pPlayer->GetInventory()->GetCurrentItem()) : 0;
			// LB also zooms a scope out (zoom_out); while looking through one it only does that.
			const bool scoped = pWeapon && pWeapon->IsZoomed() && pWeapon->GetEntity()->GetClass() != CItem::sBinocularsClass;
			if (press && !pVehicle && canMove && !scoped)
			{
				const bool binoculars = pWeapon && pWeapon->GetEntity()->GetClass() == CItem::sBinocularsClass;
				COffHand* pOffHand = static_cast<COffHand*>(m_pPlayer->GetWeaponByClass(CItem::sOffHandClass));
				if (binoculars)
					m_pPlayer->SelectLastItem(false, true);
				else if (!m_pPlayer->m_stats.mountedWeaponID && (!pOffHand || (pOffHand->GetOffHandState()==eOHS_INIT_STATE) && !(m_pPlayer->GetNanoSuit() && !m_pPlayer->GetNanoSuit()->IsActive())) && !SAFE_HUD_FUNC_RET(IsInitializing()))
					m_pPlayer->SelectItemByName("Binoculars", true);
			}
			return;
		}
		// USE also reloads (one button in the game), unless reloading has a button of its own.
		if (actionId == actions.reload && !SplitControls::Raising() && SplitControls::ReloadsAlone() && SplitControls::GamePadDown(0x4000))
			return;
		// LIE DOWN on a button of its own: down, and up again.
		if (actionId == actions.prone && SplitControls::Raising() && !SplitControls::PronesOnCrouch())
		{
			if (!press || pVehicle || m_pPlayer->m_stats.mountedWeaponID || !canMove)
				return;
			const bool lying = (m_actions & ACTION_PRONE) != 0, crouched = (m_actions & ACTION_CROUCH) != 0;
			m_actions &= ~(ACTION_PRONE | ACTION_CROUCH);
			if (!lying)
			{
				OnActionProne(m_pPlayer->GetEntityId(), actions.prone, eAAM_OnPress, 1.0f);
				if (crouched && !(m_actions & ACTION_PRONE))
					m_actions |= ACTION_CROUCH;
			}
			return;
		}
		if (actionId == actions.xi_voice_chat_talk)
		{
			if (pVehicle || m_pPlayer->m_stats.mountedWeaponID || !canMove)
			{
				s_padStanceSince = -1.0f;
				return;
			}
			if (press)
			{
				if (m_pPlayer->GetNanoSuit())
					m_pPlayer->GetNanoSuit()->Tap(eNA_Crouch);
				s_padStanceSince = SplitScreen::Seconds();
				s_padStanceAtPress = (m_actions & ACTION_PRONE) ? 2 : (m_actions & ACTION_CROUCH) ? 1 : 0;
				if (s_padStanceAtPress == 0)
					m_actions |= ACTION_CROUCH;
			}
			else if (release && s_padStanceSince >= 0.0f)
			{
				// A tap: standing -> crouched (done on press), crouched -> standing, prone -> crouched.
				s_padStanceSince = -1.0f;
				if (s_padStanceAtPress == 1)
					m_actions &= ~(ACTION_CROUCH | ACTION_PRONE);
				else if (s_padStanceAtPress == 2)
				{
					m_actions &= ~ACTION_PRONE;
					m_actions |= ACTION_CROUCH;
				}
			}
			return;
		}
	}
