// Split-screen: see "HUDScopes" in cmake/PatchSplitScreen.cmake.
namespace ScopeSides
{
	static void Strip(int x0, int x1, float viewWidth, float alpha)
	{
		if (x1 <= x0 || alpha <= 0) return;
		gEnv->pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
		gEnv->pRenderer->Draw2dImage(x0 * 800.0f / viewWidth, 0, (x1 - x0) * 800.0f / viewWidth, 600, 0, 0, 0, 0, 0, 0, 0, 0, 0, alpha);
	}

	// Black beside the movie, running out softly under its edge. "strength" (0-1) fades with the scope.
	static void Draw(IFlashPlayer* player, bool shown, float frameTime, float& strength)
	{
		const float step = frameTime / 0.15f;
		strength += shown ? step : -step;
		if (strength > 1) strength = 1;
		if (strength < 0) strength = 0;
		if (strength <= 0 || !SplitScreen::Enabled()) return;
		const int view = gEnv->pRenderer->GetWidth();
		int x = 0, y = 0, width = 0, height = 0;
		float aspect = 1;
		player->GetViewport(x, y, width, height, aspect);
		const int left = x, right = x + width;
		if (view <= 0 || width <= 0 || (left < 2 && right > view - 2)) return;
		Strip(0, left, float(view), strength);
		Strip(right, view, float(view), strength);
		const int soft = width / 10, strips = 24;
		for (int i = 0; i < strips; ++i)
		{
			const int from = soft * i / strips, to = soft * (i + 1) / strips;
			const float rest = 1.0f - (i + 0.5f) / strips;
			const float alpha = strength * rest * rest * (3 - 2 * rest);
			Strip(left + from, left + to, float(view), alpha);
			Strip(right - to, right - from, float(view), alpha);
		}
	}
}
