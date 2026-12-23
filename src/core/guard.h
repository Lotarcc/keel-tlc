// What the crash record says about the previous run.
#pragma once
namespace host {
const char* previous_mod();  // whose code was running when the game died, or ""
const char* previous_what(); // and what it was doing
bool previous_failed_in(const char* phase);
bool previous_own_fault(); // it died in the menu or content code of Keel itself
} // namespace host
