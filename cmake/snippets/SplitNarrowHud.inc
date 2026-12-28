// Split-screen: see "FlashAnimation" in cmake/PatchSplitScreen.cmake.
namespace SplitScreen { bool Enabled(); }
namespace NarrowHud
{
	enum { Fit_Middle = 1, Fit_Bottom = 2 };
	struct Entry { const CFlashAnimation* animation; int fit; };
	static std::vector<Entry>& Entries() { static std::vector<Entry>* s_entries = new std::vector<Entry>; return *s_entries; }

	static void Forget(const CFlashAnimation* animation)
	{
		std::vector<Entry>& entries = Entries();
		for (size_t i = 0; i < entries.size(); ++i)
			if (entries[i].animation == animation) { entries.erase(entries.begin() + i); return; }
	}

	static void Remember(const CFlashAnimation* animation, const char* name)
	{
		Forget(animation);
		if (!name || !SplitScreen::Enabled()) return;
		static const struct { const char* file; int fit; } s_movies[] =
		{
			{ "HUD_Subtitle.gfx", Fit_Bottom }, { "HUD_VehicleStats.gfx", Fit_Bottom },
			{ "HUD_OverlayMessage.gfx", Fit_Middle }, { "HUD_OverlayMessageFading.gfx", Fit_Middle }, { "HUD_ErrorMessages.gfx", Fit_Middle },
			{ "HUD_Area_Warning.gfx", Fit_Middle }, { "HUD_KillEvents.gfx", Fit_Middle }, { "HUD_Reboot.gfx", Fit_Middle },
		};
		const char* slash = strrchr(name, '/');
		const char* file = slash ? slash + 1 : name;
		for (size_t i = 0; i < sizeof(s_movies) / sizeof(s_movies[0]); ++i)
			if (!stricmp(file, s_movies[i].file)) { const Entry entry = { animation, s_movies[i].fit }; Entries().push_back(entry); return; }
	}

	static void Fit(const CFlashAnimation* animation, float movieRatio, float& x, float& y, float& width, float& height)
	{
		int fit = 0;
		const std::vector<Entry>& entries = Entries();
		for (size_t i = 0; i < entries.size(); ++i) if (entries[i].animation == animation) fit = entries[i].fit;
		const float viewWidth = float(gEnv->pRenderer->GetWidth()), viewHeight = float(gEnv->pRenderer->GetHeight());
		if (!fit || viewWidth <= 0 || viewHeight <= 0) return;
		// 16:9 movies keep everything that matters in their middle 4:3 part.
		const float needed = movieRatio < 4.0f / 3 ? movieRatio : 4.0f / 3;
		const float scale = viewWidth / viewHeight / needed;
		if (scale >= 1) return;
		height = viewHeight * scale;
		width = movieRatio * height;
		x = (viewWidth - width) * 0.5f;
		y = fit == Fit_Bottom ? viewHeight - height : (viewHeight - height) * 0.5f;
	}
}
