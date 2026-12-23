
	// A pad player's selection. When its button is gone (menu just opened, another page or a
	// question on top) the topmost button that is there takes over, so A always has a target.
	if(SplitScreen::PadPointer())
	{
		static float s_lostAt = -1.0f;
		const float now = gEnv->pTimer->GetAsyncTime().GetSeconds();
		if(!IsActive())
			m_sCurrentButton = "";
		if(!IsActive() || m_currentButtons.empty() || m_currentButtons.find(m_sCurrentButton) != m_currentButtons.end())
			s_lostAt = -1.0f;
		else if(s_lostAt < 0.0f)
			s_lostAt = now;
		else if(now - s_lostAt > 0.3f)	// the page's buttons arrive over a few frames
		{
			ButtonPosMap::iterator first = m_currentButtons.begin();
			for(ButtonPosMap::iterator it = m_currentButtons.begin(); it != m_currentButtons.end(); ++it)
				if(it->second.y < first->second.y - 1.0f || (fabsf(it->second.y - first->second.y) <= 1.0f && it->second.x < first->second.x))
					first = it;
			s_lostAt = -1.0f;
			HighlightButton(first);
		}
	}
	if(SplitTest::Enabled() && SplitScreen::Enabled())
	{
		static string s_state, s_buttons;
		string state, buttons;
		state.Format("open=%d selected=%s", IsActive() ? 1 : 0, m_sCurrentButton.c_str());
		if(IsActive())
			for(ButtonPosMap::iterator it = m_currentButtons.begin(); it != m_currentButtons.end(); ++it)
			{
				string entry;
				entry.Format(" %s(%.0f,%.0f)", it->first.c_str(), it->second.x, it->second.y);
				buttons += entry;
			}
		if(buttons != s_buttons)
			CryLogAlways("[SplitTest] PAUSE buttons%s", buttons.c_str());
		if(state != s_state)
			CryLogAlways("[SplitTest] PAUSE %s", state.c_str());
		s_state = state;
		s_buttons = buttons;
	}
