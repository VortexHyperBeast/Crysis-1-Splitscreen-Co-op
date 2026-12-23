			if(SplitScreen::PadPointer())
			{
				// Released where it was pressed, even if the menu changed in between.
				static Vec2 s_at(0,0);
				ButtonPosMap::iterator chosen = m_currentButtons.find(m_sCurrentButton);
				if(!IsActive() || (commit && chosen == m_currentButtons.end()))
					return false;
				if(commit)
					GetButtonClientPos(chosen, s_at);
				SplitScreen::SetPadPointing(true);
				OnHardwareMouseEvent((int)s_at.x, (int)s_at.y, commit ? HARDWAREMOUSEEVENT_LBUTTONDOWN : HARDWAREMOUSEEVENT_LBUTTONUP);
				SplitScreen::SetPadPointing(false);
				return false;
			}
