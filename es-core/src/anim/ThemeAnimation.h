#pragma once

#include "ThemeData.h"
#include "renderers/Renderer.h"
#include <string>

class ThemeAnimation
{
public:
	enum EasingMode
	{
		Linear,
		EaseIn,
		EaseInCubic,
		EaseInQuint,
		EaseOut,
		EaseOutCubic,
		EaseOutQuint,
		EaseInOut,
		Bump
	};

	ThemeAnimation()
	{
		repeat = 1;
		duration = 0;
		begin = 0;
		syncGlobal = false;
		phase = 0;
		autoReverse = false;
		easingMode = EasingMode::Linear;
		enabled = true;

		from.type = ThemeData::ThemeElement::Property::PropertyType::Unknown;
		to.type = ThemeData::ThemeElement::Property::PropertyType::Unknown;
	}

	std::string propertyName;
	int duration;
	int begin;
	bool syncGlobal;	// sync="global" : an endless animation whose position comes from one shared clock, so every copy of the
						// element (one per system in the system view) is at the same point and a restart doesn't show
	int phase;			// where in the cycle the shared clock starts it, in ms (the "begin" of a synced animation)
	bool autoReverse;	
	int repeat; // 0 = forever
	EasingMode easingMode;

	bool enabled;

	std::string enabledExpression;

	ThemeData::ThemeElement::Property from;
	ThemeData::ThemeElement::Property to;
	
	virtual ThemeData::ThemeElement::Property computeValue(double value) = 0;

	void ensureInitialValue(const ThemeData::ThemeElement::Property& initialValue)
	{
		if (from.type == ThemeData::ThemeElement::Property::PropertyType::Unknown)
			from = initialValue;

		if (to.type == ThemeData::ThemeElement::Property::PropertyType::Unknown)
			to = initialValue;
	}	
};

class ThemeFloatAnimation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		return from.f * (1.0 - value) + to.f * value;
	}	
};

class ThemeColorAnimation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		return Renderer::mixColors(from.i, to.i, value);
	}
};

class ThemeVector2Animation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		auto ret = Vector2f(
			from.v.x() * (1.0f - value) + to.v.x() * value,
			from.v.y() * (1.0f - value) + to.v.y() * value);		

		return ret;
	}
};

class ThemeVector4Animation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		return Vector4f(
			from.r.x() * (1.0f - value) + to.r.x() * value,
			from.r.y() * (1.0f - value) + to.r.y() * value,
			from.r.z() * (1.0f - value) + to.r.z() * value,
			from.r.w() * (1.0f - value) + to.r.w() * value);
	}
};

class ThemeStringAnimation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		if (value >= 0.9999)
			return to.s;

		return from.s;
	}
};

class ThemePathAnimation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		if (value >= 0.9999)
			return to.s;

		return from.s;
	}
};


class ThemeBoolAnimation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		if (value >= 0.9999)
			return to.b;

		return from.b;
	}
};


class ThemeSoundAnimation : public ThemeAnimation
{
	ThemeData::ThemeElement::Property computeValue(double value) override
	{
		if (value >= 0.9999)
			return to.s;

		return from.s;
	}
};