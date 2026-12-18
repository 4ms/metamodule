#pragma once
#include "lvgl.h"

namespace MetaModule
{

struct SystemMenuTab {

	virtual void prepare_focus(lv_group_t *group) {
	}

	// Returns true if this pages uses the back event
	virtual bool consume_back_event() {
		return false;
	}

	virtual void update() {
	}

	virtual bool is_idle() {
		return false;
	}

	// Back can't leave the tab now (an operation that can't be interrupted, or one that must finish here)
	virtual bool is_busy() {
		return false;
	}
};

} // namespace MetaModule
