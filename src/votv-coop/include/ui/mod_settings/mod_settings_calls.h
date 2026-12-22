// ui/mod_settings/mod_settings_calls.h -- reflected calls on the game's own widgets, as the settings section and its drill make
// them. A class name is the owning class of the function (a FindFunction does not climb), null for the object's own class. The
// raw field writes are ue_wrap/core/field_io's. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace ui::mod_settings::calls {

bool Void(void* obj, const wchar_t* cls, const wchar_t* fn);
bool SetBool(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, bool v);
bool SetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, float v);
bool SetByte(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, uint8_t v);   // an enum parameter
bool SetString(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s);
bool SetText(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s);
bool GetBool(void* obj, const wchar_t* cls, const wchar_t* fn, bool& out);
bool GetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, float& out);
bool GetString(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out);
bool GetText(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out);

// The game's own search test, lib_C::filterWidget: whether `name` holds every word of `prompt` (an empty prompt matches all).
// `worldContext` is any live object of the world. False when the call could not be made, `match` then untouched.
bool FilterWidget(void* worldContext, const wchar_t* name, const wchar_t* prompt, bool& match);

std::string Narrow(const std::wstring& w);

}  // namespace ui::mod_settings::calls

namespace ui::mod_settings::detail {

// A widget of a Blueprint class, made the way the game's own tree makes one; null when it was not. The one definition is
// mod_settings_section.cpp's; the Players page builds the game's settings row with it too.
void* CreateWidget(void* owner, const wchar_t* className);

}  // namespace ui::mod_settings::detail
