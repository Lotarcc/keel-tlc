// Test only: proves that a broken mod is stopped without taking the game down.
#include <keel/keel.hpp>
KEEL_MOD {
    keel::command("crash_command", "write to a null pointer", [](std::string) {
        *(volatile int*)0 = 1;
        return std::string();
    });
    keel::command("crash_tick", "crash in the next tick", [](std::string) {
        keel::on_tick([](float) { *(volatile int*)16 = 1; });
        return std::string("armed");
    });
    keel::command("typo", "read a property that does not exist",
        [](std::string) { return std::to_string(keel::find_first("GameEngine").get<float>("NoSuchThing")); });
    keel::command("wrong_type", "read a property as the wrong type",
        [](std::string) { return std::to_string(keel::find_first("GameEngine").get<float>("GameViewport")); });
}
