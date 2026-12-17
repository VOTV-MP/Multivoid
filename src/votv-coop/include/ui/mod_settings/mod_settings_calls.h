// ui/mod_settings/mod_settings_calls.h -- reflected calls and field writes on the game's own widgets, as the settings section and
// its drill make them. A class name is the owning class of the function (a FindFunction does not climb), null for the object's own
// class. A field write checks the property's type first: a screen that changed shape refuses the write instead of storing through a
// foreign layout. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace ui::mod_settings::calls {

bool Void(void* obj, const wchar_t* cls, const wchar_t* fn);
bool SetBool(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, bool v);
bool SetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, float v);
bool SetString(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s);
bool SetText(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s);
bool GetBool(void* obj, const wchar_t* cls, const wchar_t* fn, bool& out);
bool GetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, float& out);
bool GetString(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out);
bool GetText(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out);

bool WriteInt(void* obj, const wchar_t* prop, int32_t v);
bool WritePtr(void* obj, const wchar_t* prop, void* v);
bool WriteName(void* obj, const wchar_t* prop, const wchar_t* name);
bool WriteText(void* obj, const wchar_t* prop, const wchar_t* s);
int32_t TArrayNum(void* obj, const wchar_t* prop);   // -1 when the property is not found

std::string Narrow(const std::wstring& w);

}  // namespace ui::mod_settings::calls
