	// Split-screen pad layout: left stick click = sprint, B = crouch (tap) / prone (hold 0.5 s),
	// LB = binoculars, no push-to-talk. The action maps keep their bindings; the pad's own
	// buttons tell which physical button raised an action.
	if (SplitScreen::Enabled() && SplitScreen::Pad() >= 0 && !m_pPlayer->m_stats.spectatorMode)
	{
		const bool press = activationMode == eAAM_OnPress;
		const bool release = activationMode == eAAM_OnRelease;
		if (actionId == actions.crouch && ((press && SplitScreen::PadButtonDown(0x0040)) || (release && s_padStickDown)))
		{
			// A click starts sprinting; it lasts until the stick is let go or clicked again.
			s_padStickDown = press;
			if (press && !pVehicle)
			{
				s_padSprinting = !s_padSprinting;
				OnActionSprint(m_pPlayer->GetEntityId(), actions.sprint, s_padSprinting ? eAAM_OnPress : eAAM_OnRelease, s_padSprinting ? 1.0f : 0.0f);
			}
			return;
		}
		if (actionId == actions.sprint && ((press && SplitScreen::PadButtonDown(0x0100)) || (release && s_padBinocularsFromLB)))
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
				s_padStanceSince = gEnv->pTimer->GetAsyncTime().GetSeconds();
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
