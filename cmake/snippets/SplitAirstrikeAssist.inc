	// Split-screen: the source only starts a strike when the very centre of the view hits the
	// target's body within 500 m. A pad in a small view gets a 3 degree cone instead, as long as
	// nothing solid is in the way. A press that starts nothing says why in the log.
	if (SplitScreen::Enabled())
	{
		const Vec3 eye = camera.GetPosition();
		const Vec3 view = camera.GetViewdir().GetNormalized();
		EntityId best = 0;
		float bestAngle = 3.0f;
		for (it = m_possibleAirStrikeTargets.begin(); it != m_possibleAirStrikeTargets.end(); ++it)
		{
			IEntity* pEntity = gEnv->pEntitySystem->GetEntity(*it);
			if (!pEntity)
				continue;
			AABB box;
			pEntity->GetWorldBounds(box);
			const Vec3 centre = box.IsEmpty() ? pEntity->GetWorldPos() : box.GetCenter();
			const float radius = box.IsEmpty() ? 0.0f : box.GetRadius();
			const Vec3 to = centre - eye;
			const float distance = to.GetLength();
			if (distance < 0.1f)
				continue;
			const float angle = RAD2DEG(acosf(clamp_tpl(view.Dot(to / distance), -1.0f, 1.0f)));
			ray_hit hit;
			const bool blocked = gEnv->pPhysicalWorld->RayWorldIntersection(eye, to, ent_terrain|ent_static, (13&rwi_pierceability_mask), &hit, 1, &pSkipEnt, pSkipEnt?1:0) != 0
				&& hit.dist < distance - radius - 2.0f && hit.pCollider != pEntity->GetPhysics();
			CryLogAlways("[SplitScreen] AIRSTRIKE aim target=%s distance=%.0f angle=%.1f blocked=%d hidden=%d", pEntity->GetName(), distance, angle, blocked ? 1 : 0, pEntity->IsHidden() ? 1 : 0);
			if (!blocked && !pEntity->IsHidden() && distance < 1000.0f && angle < bestAngle)
			{
				bestAngle = angle;
				best = *it;
			}
		}
		if (best)
		{
			UpdateAirStrikeTarget(best);
			LockTarget(best, eLT_Locking, false);
			m_animAirStrike.Invoke("startCountdown");
			HUD_CALL_LISTENERS(OnAirstrike(1, best));
			return true;
		}
	}
