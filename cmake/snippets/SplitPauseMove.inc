	if(SplitScreen::PadPointer())
	{
		// The nearest-button search that follows a move may pick a neighbour.
		const string name = button->first;
		SplitScreen::SetPadPointing(true);
		OnHardwareMouseEvent((int)pos.x, (int)pos.y, HARDWAREMOUSEEVENT_MOVE);
		SplitScreen::SetPadPointing(false);
		m_sCurrentButton = name;
		return;
	}
