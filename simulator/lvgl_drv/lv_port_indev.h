#pragma once

#include "lvgl.h"
#include <SDL2/SDL.h>
#include <array>
#include <cstdint>
#include <vector>

enum QuitEvent {
	LV_QUIT_NONE,
	LV_REBOOT,
	LV_SHUTDOWN,
	LV_QUIT,
	LV_QUIT_OTHER,
};

// Each action can be bound to multiple keys: any key in the list triggers the action.
struct RotaryEncoderKeys {
	std::vector<SDL_Keycode> turn_cw;
	std::vector<SDL_Keycode> turn_ccw;
	std::vector<SDL_Keycode> click;
	std::vector<SDL_Keycode> aux_button;
	std::vector<SDL_Keycode> quit;
	std::vector<SDL_Keycode> param_inc;
	std::vector<SDL_Keycode> param_dec;
	std::vector<SDL_Keycode> param_fine_toggle;
	std::vector<SDL_Keycode> prev_knobset;
	std::vector<SDL_Keycode> next_knobset;
	// One key per function button, in FunctionButton order (NAV1-6, PLAY, KNOBSET)
	std::vector<SDL_Keycode> function_buttons;
	std::vector<SDL_Keycode> ctl_cw;
	std::vector<SDL_Keycode> ctl_ccw;
	std::vector<SDL_Keycode> ctl_click;
};

enum class ButtonEvent { None, Pressed, Released };

struct LvglEncoderSimulatorDriver {

	LvglEncoderSimulatorDriver(RotaryEncoderKeys &keys);
	~LvglEncoderSimulatorDriver();

	QuitEvent get_quit();
	bool aux_button_just_pressed();
	bool aux_button_just_released();
	int rotary_turn_motion();
	int rotary_push_turn_motion();
	bool rotary_is_pressed();
	uint32_t ext_buttons_just_pressed();
	uint32_t ext_buttons_just_released();
	// Function buttons and the Control encoder (bit n: the nth key in RotaryEncoderKeys::function_buttons)
	uint32_t function_buttons_just_pressed();
	uint32_t function_buttons_just_released();
	int ctl_turn_motion();
	ButtonEvent ctl_button_event();

	bool param_inc();
	bool param_dec();
	bool param_fine();
	int knobset_changed();
	unsigned selected_param();
	unsigned selected_outchan();
	unsigned selected_inchan();

private:
	void set_quit(QuitEvent);
	void handle_key_up(SDL_Keycode key, lv_indev_data_t *data);

	static void keyboard_rotary_read_cb(lv_indev_drv_t *, lv_indev_data_t *);
	static inline LvglEncoderSimulatorDriver *_instance;

	RotaryEncoderKeys &keys;
	lv_indev_drv_t indev_drv_keyboard_encoder;
	lv_indev_t *indev_encoder;
	QuitEvent quit_event = LV_QUIT_NONE;

	ButtonEvent rotary_pressed = ButtonEvent::None;
	ButtonEvent aux_pressed = ButtonEvent::None;

	// Button Expander buttons (bitmasks)
	uint32_t ext_buttons_held = 0;
	uint32_t ext_buttons_pressed = 0;
	uint32_t ext_buttons_released = 0;

	uint32_t function_buttons_held = 0;
	uint32_t function_buttons_pressed = 0;
	uint32_t function_buttons_released = 0;

	int ctl_turn = 0;
	ButtonEvent ctl_pressed = ButtonEvent::None;

	int rotary_push_turn = 0;
	int rotary_turn = 0;

	bool param_inc_pressed = false;
	bool param_dec_pressed = false;
	bool param_fine_mode = false;
	int knobset_change = 0;
	unsigned last_selected_param = 0;
	unsigned last_selected_outchan = 0;
	unsigned last_selected_inchan = 0;
};
