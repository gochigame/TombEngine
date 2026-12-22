#pragma once

#include <array>
#include <vector>

#include <sol.hpp>

#include "Scripting/Internal/ScriptSandbox.h"

// Safe replacements of sol container functions, only used if sandbox is enabled. By default sol hands out references and
// iterators which become invalid if the container is changed or garbage collected, and doesn't check types of assigned values.
// Must be included before any container is bound, therefore it's included by framework.h.

namespace TEN::Scripting::Sandbox
{
	template <typename TBinding, typename TContainer, bool IS_FIXED>
	struct ScriptContainer : sol::container_detail::usertype_container_default<TBinding>
	{
		using Base	= sol::container_detail::usertype_container_default<TBinding>;
		using Value = typename TContainer::value_type;

		static TContainer& GetSelf(lua_State* state)
		{
			auto self = sol::stack::unqualified_check_get<TContainer*>(state, 1);
			if (!self || *self == nullptr)
				luaL_error(state, "container expected");

			return **self;
		}

		static int GetElement(lua_State* state)
		{
			auto& self = GetSelf(state);
			int isInteger = 0;
			auto index = lua_tointegerx(state, 2, &isInteger);

			if (!isInteger || index < 1 || index > (lua_Integer)self.size())
			{
				lua_pushnil(state);
				return 1;
			}

			auto& value = self[(size_t)index - 1];

			// Elements of a vector may move, therefore return a copy if possible.
			if constexpr (!IS_FIXED && std::is_copy_constructible_v<Value>)
			{
				return sol::stack::push(state, Value(value));
			}
			else
			{
				sol::stack::push_reference(state, sol::detail::deref_move_only(value));

				// Element must keep its container alive.
				if (lua_type(state, -1) == LUA_TUSERDATA)
				{
					lua_pushvalue(state, 1);
					lua_setuservalue(state, -2);
				}

				return 1;
			}
		}

		static int SetElement(lua_State* state)
		{
			auto& self = GetSelf(state);
			auto index = luaL_checkinteger(state, 2);
			if (index < 1 || index > (lua_Integer)self.size())
				return luaL_error(state, "container index is out of range");

			if constexpr (std::is_copy_assignable_v<Value>)
			{
				if (!sol::stack::check<Value>(state, 3, &sol::no_panic))
					return luaL_error(state, "container element has a different type");

				self[(size_t)index - 1] = sol::stack::get<Value>(state, 3);
				return 0;
			}
			else
			{
				return luaL_error(state, "container is read-only");
			}
		}

		static int GetNext(lua_State* state)
		{
			auto index = luaL_optinteger(state, 2, 0) + 1;
			lua_settop(state, 1);
			lua_pushinteger(state, index);
			GetElement(state);

			if (lua_isnil(state, -1))
				return 1;

			lua_pushinteger(state, index);
			lua_insert(state, -2);
			return 2;
		}

		static int StartIteration(lua_State* state)
		{
			GetSelf(state);
			lua_pushcfunction(state, GetNext);
			lua_pushvalue(state, 1);
			lua_pushinteger(state, 0);
			return 3;
		}

		static int ThrowUnavailable(lua_State* state)
		{
			return luaL_error(state, "container can't be resized in the sandbox, assign a new table instead");
		}

		static int at(lua_State* state)		   { return IsEnabled() ? GetElement(state)		  : Base::at(state); }
		static int get(lua_State* state)	   { return IsEnabled() ? GetElement(state)		  : Base::get(state); }
		static int index_get(lua_State* state) { return IsEnabled() ? GetElement(state)		  : Base::index_get(state); }
		static int set(lua_State* state)	   { return IsEnabled() ? SetElement(state)		  : Base::set(state); }
		static int index_set(lua_State* state) { return IsEnabled() ? SetElement(state)		  : Base::index_set(state); }
		static int add(lua_State* state)	   { return IsEnabled() ? ThrowUnavailable(state) : Base::add(state); }
		static int insert(lua_State* state)	   { return IsEnabled() ? ThrowUnavailable(state) : Base::insert(state); }
		static int clear(lua_State* state)	   { return IsEnabled() ? ThrowUnavailable(state) : Base::clear(state); }
		static int erase(lua_State* state)	   { return IsEnabled() ? ThrowUnavailable(state) : Base::erase(state); }
		static int find(lua_State* state)	   { return IsEnabled() ? ThrowUnavailable(state) : Base::find(state); }
		static int index_of(lua_State* state)  { return IsEnabled() ? ThrowUnavailable(state) : Base::index_of(state); }
		static int pairs(lua_State* state)	   { return IsEnabled() ? StartIteration(state)	  : Base::pairs(state); }
		static int ipairs(lua_State* state)	   { return IsEnabled() ? StartIteration(state)	  : Base::ipairs(state); }

		static int next(lua_State* state)
		{
			if (!IsEnabled())
				return Base::next(state);

			lua_pushcfunction(state, GetNext);
			return 1;
		}
	};
}

namespace sol
{
	template <typename T, typename TAllocator>
	struct usertype_container<std::vector<T, TAllocator>> :
		TEN::Scripting::Sandbox::ScriptContainer<std::vector<T, TAllocator>, std::vector<T, TAllocator>, false> {};

	template <typename T, typename TAllocator>
	struct usertype_container<as_container_t<std::vector<T, TAllocator>>> :
		TEN::Scripting::Sandbox::ScriptContainer<as_container_t<std::vector<T, TAllocator>>, std::vector<T, TAllocator>, false> {};

	template <typename T, size_t COUNT>
	struct usertype_container<std::array<T, COUNT>> :
		TEN::Scripting::Sandbox::ScriptContainer<std::array<T, COUNT>, std::array<T, COUNT>, true> {};

	template <typename T, size_t COUNT>
	struct usertype_container<as_container_t<std::array<T, COUNT>>> :
		TEN::Scripting::Sandbox::ScriptContainer<as_container_t<std::array<T, COUNT>>, std::array<T, COUNT>, true> {};
}
