#pragma once

#include "Specific/level.h"

// Wrappers for script objects which point to level data. Scripts may keep such objects after the level was unloaded,
// in this case any access throws an exception, which is reported as a script error.

class LevelStamp
{
private:
	unsigned int _generation = LevelGeneration;

protected:
	void Check() const
	{
		if (_generation != LevelGeneration)
			throw TENScriptException("Attempted to use an object of a level which is no longer loaded.");
	}
};

template <typename T>
class LevelReference : public LevelStamp
{
private:
	T* _object = nullptr;

public:
	LevelReference(T& object) : _object(&object) {}

	T& operator *() const
	{
		Check();
		return *_object;
	}

	T* operator ->() const
	{
		return &**this;
	}
};

template <typename T>
class LevelValue : public LevelStamp
{
private:
	T _value = {};

public:
	LevelValue() = default;
	LevelValue(const T& value) : _value(value) {}

	T& operator *()
	{
		Check();
		return _value;
	}

	const T& operator *() const
	{
		Check();
		return _value;
	}

	T* operator ->()
	{
		return &**this;
	}

	const T* operator ->() const
	{
		return &**this;
	}
};
