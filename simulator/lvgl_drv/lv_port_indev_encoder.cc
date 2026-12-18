// SPDX-License-Identifier: MIT

#include "lv_port_indev.h"
#include "lvgl.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <utility>

static bool matches(std::vector<SDL_Keycode> const &binding, SDL_Keycode key) {
	return std::ranges::find(binding, key) != binding.end();
}

LvglEncoderSimulatorDriver::LvglEncoderSimulatorDriver(RotaryEncoderKeys &keys)
	: keys{keys} {

	SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);

	lv_indev_drv_init(&indev_drv_keyboard_encoder);
	indev_drv_keyboard_encoder.type = LV_INDEV_TYPE_ENCODER;
	indev_drv_keyboard_encoder.read_cb = keyboard_rotary_read_cb;
	indev_encoder = lv_indev_drv_register(&indev_drv_keyboard_encoder);

	set_quit(LV_QUIT_NONE);
	_instance = this;

	lv_log("Starting LVGL\n");
}

// #define MONKEYROTARY
void LvglEncoderSimulatorDriver::keyboard_rotary_read_cb(lv_indev_drv_t *, lv_indev_data_t *data) {
	auto &keys = _instance->keys;
	auto &rotary_pressed = _instance->rotary_pressed;
	auto &aux_pressed = _instance->aux_pressed;
	auto &rotary_push_turn = _instance->rotary_push_turn;
	auto &rotary_turn = _instance->rotary_turn;

#ifdef MONKEYROTARY

	static bool rot_is_pressed = false;
	static bool back_is_pressed = false;

	//1/8 chance of moving rotary if button not pressed
	data->enc_diff = 0;
	if (!rot_is_pressed) {
		if ((rand() & 0b111) == 0b111) {
			data->enc_diff = rand() & 1 ? -1 : 1;
			if (data->enc_diff == 1)
				printf(">\n");
			if (data->enc_diff == -1)
				printf("<\n");
		}
	}
	rotary_turn = data->enc_diff;

	// 1/32 chance of clicking
	if (!rot_is_pressed) {
		if ((rand() & 0b11'111) == 0b00'000) {
			rot_is_pressed = true;
			rotary_pressed = ButtonEvent::Pressed;
			printf("PRESS\n");
		}
	}

	// if pressing rotary then 3/4 chance of releasing
	else
	{
		if ((rand() & 0b11) != 0b00) {
			rot_is_pressed = false;
			rotary_pressed = ButtonEvent::Released;
			printf("RELEASE\n");
		}
	}

	// 1/256 chance of pressing back
	if ((rand() & 0xFF) == 0xAA) {
		aux_pressed = ButtonEvent::Pressed;
		back_is_pressed = true;
		printf("BACK (press)\n");
	} else {
		// Release the back button on the next time
		if (back_is_pressed) {
			back_is_pressed = false;
			aux_pressed = ButtonEvent::Released;
			printf("BACK(release)\n");
		}
	}

	data->state = rot_is_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;

	return;

#endif

	SDL_Event e;

	data->continue_reading = false;

	if (SDL_PollEvent(&e)) {

		if (e.type == SDL_WINDOWEVENT) {
			if (e.window.event == SDL_WINDOWEVENT_CLOSE) {
				_instance->set_quit(LV_QUIT);
			}
		}

		if (e.type == SDL_KEYDOWN && e.key.state == SDL_PRESSED) {
			if (matches(keys.click, e.key.keysym.sym) && e.key.repeat == 0) {
				rotary_pressed = ButtonEvent::Pressed;
			}

			if (matches(keys.aux_button, e.key.keysym.sym) && e.key.repeat == 0) {
				aux_pressed = ButtonEvent::Pressed;
			}

			// Shift + 1-8 press buttons 1-8 on Button Expander 1
			if ((e.key.keysym.mod & KMOD_SHIFT) && e.key.repeat == 0) {
				if (auto key = e.key.keysym.sym; key >= '1' && key <= '8') {
					auto bit = 1u << (key - '1');
					_instance->ext_buttons_held |= bit;
					_instance->ext_buttons_pressed |= bit;
				}
			}

			if (e.key.repeat == 0) {
				if (auto it = std::ranges::find(keys.function_buttons, e.key.keysym.sym);
					it != keys.function_buttons.end())
				{
					auto bit = 1u << (it - keys.function_buttons.begin());
					_instance->function_buttons_held |= bit;
					_instance->function_buttons_pressed |= bit;
				}

				if (matches(keys.ctl_click, e.key.keysym.sym))
					_instance->ctl_pressed = ButtonEvent::Pressed;
			}

			if (matches(keys.ctl_cw, e.key.keysym.sym))
				_instance->ctl_turn++;
			if (matches(keys.ctl_ccw, e.key.keysym.sym))
				_instance->ctl_turn--;

			if (matches(keys.turn_cw, e.key.keysym.sym)) {
				if (rotary_pressed == ButtonEvent::Pressed)
					rotary_push_turn++;
				else {
					data->enc_diff += 1;
					rotary_turn++;
				}
			}

			if (matches(keys.turn_ccw, e.key.keysym.sym)) {
				if (rotary_pressed == ButtonEvent::Pressed)
					rotary_push_turn--;
				else {
					data->enc_diff -= 1;
					rotary_turn--;
				}
			}
		}

		else if (e.type == SDL_KEYUP && e.key.state == SDL_RELEASED)
		{
			_instance->handle_key_up(e.key.keysym.sym, data);
		}
	}

	if (rotary_pressed == ButtonEvent::Pressed) {
		data->state = LV_INDEV_STATE_PRESSED;
	} else {
		data->state = LV_INDEV_STATE_RELEASED;
	}

	//Is there more input events?
	data->continue_reading = (SDL_PollEvent(NULL) != 0);
}

void LvglEncoderSimulatorDriver::handle_key_up(SDL_Keycode key, lv_indev_data_t *data) {
	if (matches(keys.quit, key)) {
		_instance->set_quit(LV_QUIT);
	}

	if (matches(keys.aux_button, key)) {
		aux_pressed = ButtonEvent::Released;
	}

	if (matches(keys.click, key)) {
		rotary_pressed = ButtonEvent::Released;
	}

	if (auto it = std::ranges::find(keys.function_buttons, key); it != keys.function_buttons.end()) {
		auto bit = 1u << (it - keys.function_buttons.begin());
		if (function_buttons_held & bit) {
			function_buttons_held &= ~bit;
			function_buttons_released |= bit;
		}
	}

	if (matches(keys.ctl_click, key))
		ctl_pressed = ButtonEvent::Released;

	if (matches(keys.param_inc, key)) {
		_instance->param_inc_pressed = true;
	}

	if (matches(keys.param_fine_toggle, key)) {
		_instance->param_fine_mode = !_instance->param_fine_mode;
	}

	if (matches(keys.param_dec, key)) {
		_instance->param_dec_pressed = true;
	}

	if (matches(keys.next_knobset, key)) {
		_instance->knobset_change++;
	}

	if (matches(keys.prev_knobset, key)) {
		_instance->knobset_change--;
	}

	// 1-8 select which patch output to route to the soundcard left output.
	// Patch output (L + 1) % 8 will be routed to the soundcard right output.
	// If the key was pressed with Shift, it's a Button Expander button: release it
	// (even if Shift was let go first)
	if (key >= '1' && key <= '8') {
		auto bit = 1u << (key - '1');
		if (ext_buttons_held & bit) {
			ext_buttons_held &= ~bit;
			ext_buttons_released |= bit;
		} else
			last_selected_outchan = key - '1';
	}

	// Keys A - F select params 0 - 5 (knobs A,B,C,D,E,F)
	// Keys u - z select params 6 - 11 (knobs u,v,w,x,y,z)
	if (key >= 'a' && key <= 'f')
		last_selected_param = key - 'a';
	if (key >= 'u' && key <= 'z')
		last_selected_param = key - 'u' + 6;
}

LvglEncoderSimulatorDriver::~LvglEncoderSimulatorDriver() {
	SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}

// Getter and Setters

QuitEvent LvglEncoderSimulatorDriver::get_quit() {
	return quit_event;
}

void LvglEncoderSimulatorDriver::set_quit(QuitEvent event) {
	quit_event = event;
}

bool LvglEncoderSimulatorDriver::aux_button_just_pressed() {
	if (aux_pressed == ButtonEvent::Pressed) {
		aux_pressed = ButtonEvent::None;
		return true;
	}
	return false;
}

bool LvglEncoderSimulatorDriver::aux_button_just_released() {
	if (aux_pressed == ButtonEvent::Released) {
		aux_pressed = ButtonEvent::None;
		return true;
	}
	return false;
}

uint32_t LvglEncoderSimulatorDriver::ext_buttons_just_pressed() {
	return std::exchange(ext_buttons_pressed, 0);
}

uint32_t LvglEncoderSimulatorDriver::ext_buttons_just_released() {
	return std::exchange(ext_buttons_released, 0);
}

uint32_t LvglEncoderSimulatorDriver::function_buttons_just_pressed() {
	return std::exchange(function_buttons_pressed, 0);
}

uint32_t LvglEncoderSimulatorDriver::function_buttons_just_released() {
	return std::exchange(function_buttons_released, 0);
}

int LvglEncoderSimulatorDriver::ctl_turn_motion() {
	return std::exchange(ctl_turn, 0);
}

ButtonEvent LvglEncoderSimulatorDriver::ctl_button_event() {
	return std::exchange(ctl_pressed, ButtonEvent::None);
}

int LvglEncoderSimulatorDriver::rotary_push_turn_motion() {
	auto t = rotary_push_turn;
	rotary_push_turn = 0;
	return t;
}

int LvglEncoderSimulatorDriver::rotary_turn_motion() {
	auto t = rotary_turn;
	rotary_turn = 0;
	return t;
}

bool LvglEncoderSimulatorDriver::rotary_is_pressed() {
	return rotary_pressed == ButtonEvent::Pressed;
}

bool LvglEncoderSimulatorDriver::param_inc() {
	bool pressed = param_inc_pressed;
	param_inc_pressed = false;
	return pressed;
}

bool LvglEncoderSimulatorDriver::param_dec() {
	bool pressed = param_dec_pressed;
	param_dec_pressed = false;
	return pressed;
}

bool LvglEncoderSimulatorDriver::param_fine() {
	return param_fine_mode;
}

int LvglEncoderSimulatorDriver::knobset_changed() {
	auto change = knobset_change;
	knobset_change = 0;
	return change;
}

unsigned LvglEncoderSimulatorDriver::selected_param() {
	return last_selected_param;
}

unsigned LvglEncoderSimulatorDriver::selected_outchan() {
	return last_selected_outchan;
}

unsigned LvglEncoderSimulatorDriver::selected_inchan() {
	return last_selected_inchan;
}
