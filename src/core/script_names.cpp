// The names an object knows, only to say "did you mean" in an error message. The API has no list of them, and a message is
// no reason to give it one, so this asks the engine directly.
#include "engine.h"
#include "script_internal.h"

std::vector<std::string> script::member_names(KeelObj h) {
    std::vector<std::string> r;
    if (!ue::alive(h)) return r;
    for (ue::UStruct* c = ((ue::UObject*)h.ptr)->cls; c; c = c->super) {
        for (auto p = c->props; p; p = (ue::FProperty*)p->next) r.push_back(ue::str(p->name));
        for (auto f = c->children; f; f = f->next) r.push_back(ue::str(f->name));
    }
    return r;
}
