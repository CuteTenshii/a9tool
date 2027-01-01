#pragma once
#include <cstdint>
#include <string>

// The game's own translated texts.
namespace game::text {

void install_hook(uintptr_t base);

// Brand and model of a car of the garage, in the game's language. "Car 94" when the game's
// texts could not be read. Game thread only.
std::string car_name(void* car);

// The game's text with this id, on one line. Empty when it could not be read. Game thread only.
std::string by_id(int32_t text_id);

// False when strings of the game cannot be made on this build.
bool can_make_strings(uintptr_t base);

// The same for strings that a function of the game makes.
bool can_release_strings(uintptr_t base);

// A string of the game, released at the end. Game thread only.
class String {
public:
    // Empty, for a function of the game to fill through out().
    String() = default;
    explicit String(const std::string& text);
    ~String();
    String(const String&) = delete;
    String& operator=(const String&) = delete;

    // 0 when it could not be made.
    uintptr_t  get() const { return m_string; }
    uintptr_t* out() { return &m_string; }

private:
    uintptr_t m_string = 0;
};

} // namespace game::text
