// ue_wrap/core/late_class.h -- a dev count of the class tests that answer "no" to an object of the very class they test
// for, because that class is not listed yet: an object can stand in a loading world before the class index has its
// class. Off until a probe turns it on.

#pragma once

#include <cstdint>

namespace ue_wrap::late_class {

enum class Reader : uint8_t { Walker, Clump, Count };

// Any thread. While off, a class test pays one relaxed load, and only while its class is unknown.
void SetCounting(bool on);
bool Counting();

// From a class test whose class is unknown: counts the answer when `cls` or one of its `maxHops` supers is named
// `name`, and logs the first of each reader. Any thread.
void Note(Reader reader, void* cls, const wchar_t* name, int maxHops);

uint64_t Total(Reader reader);

}  // namespace ue_wrap::late_class
