	if(IsActive() && SplitTest::Enabled() && SplitScreen::Enabled())
	{
		static string s_logged;
		const string command = string(szCommand) + " " + (szArgs ? szArgs : "");
		if(command != s_logged)
			CryLogAlways("[SplitTest] PAUSE command %s", command.c_str());
		s_logged = command;
	}
	if(IsActive() && g_pGame->GetIGameFramework()->GetClientChannel())
	{
		const SplitScreen::EMenuCommand allowed = SplitScreen::MenuCommand(szCommand);
		if(allowed != SplitScreen::MenuCommand_Allowed)
		{
			CryLogAlways("[SplitScreen] Pause menu: %s is not available in a split-screen game", szCommand);
			if(allowed == SplitScreen::MenuCommand_Refused && m_pCurrentFlashMenuScreen)
			{
				m_pCurrentFlashMenuScreen->Invoke("setErrorTextNonLocalized", "Not available in a split-screen game.");
				m_pCurrentFlashMenuScreen->Invoke("showErrorMessage", "Box1");
			}
			return;
		}
	}
