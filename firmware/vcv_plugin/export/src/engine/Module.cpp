#include "engine/Module.hpp"
#include "CoreModules/elements/units.hh"
#include "app/ModuleWidget.hpp"
#include "console/pr_dbg.hh"
#include "jansson.h"
#include "vcv_plugin/internal/nanovg_pixbuf.hh"
#include "vcv_plugin/internal/rack_graphic_display.hh"
#include <array>
#include <context.hpp>
#include <engine/Engine.hpp>
#include <string_view>

namespace rack::engine
{

struct Module::Internal {
	struct Display {
		rack::widget::Widget *widget{};
		rack::app::ModuleWidget::DrawArgs args{};
		bool step_only{};
	};

	std::map<int, Display> displays;

	static widget::Widget *find_widget(Module const &module, int display_id) {
		if (!module.module_widget)
			return nullptr;

		for (auto &gr : module.module_widget->get_drawable_widgets()) {
			if (gr.element_idx == (unsigned)display_id)
				return gr.widget;
		}
		return nullptr;
	}

	static uint32_t calc_px_per_3U(widget::Widget const &widget, unsigned width) {
		auto boxwidth = std::abs(widget.box.getWidth());

		// FIXME: this is a round-about way to determine pp3u (and is off by a little bit)
		uint32_t box_px = MetaModule::svgpx_to_pngpx(boxwidth, 240);
		uint32_t px_per_3U = box_px != 0 ? std::round((float)width / box_px * 240) : 180;

		if (px_per_3U < 180) {
			pr_err("Module::show_graphic_display(): pp3=%u, width=%u box.getWidth()=%f\n",
				   px_per_3U,
				   width,
				   widget.box.getWidth());
		}

		return px_per_3U;
	}

	Display &show_display(int display_id, widget::Widget *widget, NVGcontext *vg) {
		// In case it's already being shown
		hide_display(display_id);

		auto &disp = displays[display_id];
		disp.widget = widget;
		disp.args.vg = vg;
		disp.args.fb = nullptr;
		disp.step_only = (vg == nullptr);
		return disp;
	}

	void hide_display(int display_id) {
		if (auto entry = displays.find(display_id); entry != displays.end()) {
			auto &disp = entry->second;
			if (disp.args.vg) {
				pr_trace("rack hide_graphic_display(): delete NVGcontext %p\n", disp.args.vg);
				nvgDeletePixelBufferContext(disp.args.vg);
				disp.args.vg = nullptr;
			}
		}
	}
};

Module::Module()
	: internal{new Internal} {
}

Module::~Module() {
	for (auto paramQuantity : paramQuantities) {
		if (paramQuantity)
			delete paramQuantity;
	}
	for (auto inputInfo : inputInfos) {
		if (inputInfo)
			delete inputInfo;
	}
	for (auto outputInfo : outputInfos) {
		if (outputInfo)
			delete outputInfo;
	}
	for (auto lightInfo : lightInfos) {
		if (lightInfo)
			delete lightInfo;
	}

	for (auto &[id, _] : internal->displays) {
		hide_graphic_display(id);
	}

	delete internal;
}

void Module::load_state(std::string_view state_data) {
	if (state_data.size() == 0) {
		onReset();
		return;
	}

	json_error_t err;

	json_t *root = json_loadb((char *)state_data.data(), state_data.size(), 0, &err);
	if (!root) {
		pr_err("JSON decode error: %d:%d %s\n", err.line, err.column, err.text);
		return;
	}

	// We need to check if the incoming state data is a preset or patch.
	// Sometimes presets use `params`, and other times they use the `data` node.
	// Patch files ususally are missing plugin, model, and version.
	const auto is_preset = [root]() {
		std::array<std::string_view, 3> req_nodes = {
			"plugin",
			"model",
			"version",
		};

		for (const auto node : req_nodes) {
			if (!json_object_get(root, node.data())) {
				return false;
			}
		}
		// Presets have either data or params, or both
		if (!json_object_get(root, "data") && !json_object_get(root, "params"))
			return false;

		return true;
	}();

	if (is_preset) {
		if (auto node = json_object_get(root, "data"); node) {
			this->dataFromJson(node);
		}
		if (auto node = json_object_get(root, "params"); node) {
			this->paramsFromJson(node);
		}
	} else {
		this->dataFromJson(root);
	}

	json_decref(root);
}

std::string Module::save_state() {
	json_t *dataJ = this->dataToJson();

	if (!dataJ)
		return {};

	std::string state_data;
	auto sz = json_dumpb(dataJ, nullptr, 0, JSON_COMPACT);
	if (sz > 0) {
		state_data.resize(sz);
		json_dumpb(dataJ, (char *)state_data.data(), sz, JSON_COMPACT);
	}

	json_decref(dataJ);

	return state_data;
}

void Module::config(int num_params, int num_inputs, int num_outputs, int num_lights) {
	params.resize(num_params);
	for (auto &x : params)
		x.value = 0;

	inputs.resize(num_inputs);
	for (auto &x : inputs)
		x.setVoltage(0.f);

	outputs.resize(num_outputs);
	for (auto &x : outputs)
		x.setVoltage(0.f);

	lights.resize(num_lights);
	for (auto &x : lights)
		x.value = 0;

	paramQuantities.resize(num_params);

	inputInfos.resize(num_inputs);

	outputInfos.resize(num_outputs);

	lightInfos.resize(num_lights);
}

void Module::update(const ProcessArgs &args, bool bypassed) {
	if (bypassed)
		processBypass(args);
	else
		process(args);
}

void Module::processBypass(const ProcessArgs &args) {
	for (BypassRoute &bypassRoute : bypassRoutes) {
		// Route input voltages to output
		Input &input = inputs[bypassRoute.inputId];
		Output &output = outputs[bypassRoute.outputId];
		int channels = input.getChannels();
		for (int c = 0; c < channels; c++) {
			float v = input.getVoltage(c);
			output.setVoltage(v, c);
		}
		output.setChannels(channels);
	}
}

std::string Module::createPatchStorageDirectory() {
	return "";
}

std::string Module::getPatchStorageDirectory() {
	return "";
}

void Module::set_samplerate(float rate) {
	APP->engine->setSampleRate(rate);
	args.sampleRate = rate;
	args.sampleTime = 1.f / rate;
	onSampleRateChange({.sampleRate = rate, .sampleTime = 1.f / rate});
}

json_t *Module::toJson() {
	return nullptr;
}

void Module::fromJson(json_t *rootJ) {
}

json_t *Module::paramsToJson() {
	json_t *rootJ = json_array();
	for (size_t paramId = 0; paramId < paramQuantities.size(); paramId++) {
		if (!paramQuantities[paramId])
			continue;

		// Don't serialize unbounded Params
		if (!paramQuantities[paramId]->isBounded())
			continue;

		json_t *paramJ = paramQuantities[paramId]->toJson();

		json_object_set_new(paramJ, "id", json_integer(paramId));

		json_array_append_new(rootJ, paramJ);
	}
	return rootJ;
}

void Module::paramsFromJson(json_t *rootJ) {
	size_t i{};
	json_t *paramJ{};
	json_array_foreach(rootJ, i, paramJ) {
		// Get paramId
		json_t *paramIdJ = json_object_get(paramJ, "id");
		// Legacy v0.6 to <v1
		if (!paramIdJ)
			paramIdJ = json_object_get(paramJ, "paramId");
		size_t paramId{};
		if (paramIdJ)
			paramId = json_integer_value(paramIdJ);
		// Use index if all else fails
		else
			paramId = i;

		// Check ID bounds
		if (paramId >= paramQuantities.size())
			continue;

		ParamQuantity *pq = paramQuantities[paramId];
		// Check that the Param is bounded
		if (!pq->isBounded())
			continue;

		json_t *valueJ = json_object_get(paramJ, "value");
		if (valueJ)
			pq->setImmediateValue(json_number_value(valueJ));
	}
}

void Module::onReset(const ResetEvent &e) {
}

void Module::onRandomize(const RandomizeEvent &e) {
}

bool Module::isBypassed() {
	// CoreProcessor::bypassed is maintained by the MetaModule engine
	return bypassed;
}

void Module::show_graphic_display(int display_id, std::span<uint32_t> pix_buffer, unsigned width, lv_obj_t *canvas) {
	auto widget = Internal::find_widget(*this, display_id);
	if (!widget) {
		pr_warn("rack::Module::show_graphic_display() could not find widget (id: %d, w: %u)\n", display_id, width);
		return;
	}

	if (pix_buffer.size() && width) {
		auto px_per_3U = Internal::calc_px_per_3U(*widget, width);
		internal->show_display(display_id, widget, nvgCreatePixelBufferContext(canvas, pix_buffer, width, px_per_3U));

		pr_trace("rack show_graphic_display(): id:%d (%u x %zu, 3u=%u)\n",
				 display_id,
				 width,
				 pix_buffer.size() / width,
				 px_per_3U);
	} else {
		internal->show_display(display_id, widget, nullptr);
		pr_dbg("rack::Module::show_graphic_display(): step()-only display id:%u\n", display_id);
	}
}

bool Module::draw_graphic_display(int display_id) {
	if (auto entry = internal->displays.find(display_id); entry != internal->displays.end()) {

		auto &disp = entry->second;

		// Non-drawable item: just call step()
		if (disp.step_only) {
			disp.widget->step();
			return true;
		}

		if (!disp.widget->isVisible())
			return false;

		if (!disp.args.vg)
			return false;

		rack::contextGet()->window->vg = disp.args.vg;

		nvgBeginRecordedFrame(disp.args.vg);
		nvgBeginFrame(disp.args.vg, disp.widget->box.getWidth(), disp.widget->box.getHeight(), 1);

		disp.args.clipBox = disp.widget->getBox().zeroPos();

		disp.widget->step();

		// Iterate children
		for (auto *child : disp.widget->children) {
			if (child->isVisible())
				child->step();
		}

		disp.widget->draw(disp.args);
		disp.widget->drawLayer(disp.args, 1);

		nvgEndFrame(disp.args.vg);

		// Text is not included in this: labels are LVGL objects, which redraw themselves when changed
		return nvgCommitRecordedFrame(disp.args.vg);
	} else {
		pr_err("cannot find display %d\n", display_id);
		return false;
	}
}

void Module::hide_graphic_display(int display_id) {
	internal->hide_display(display_id);
}

} // namespace rack::engine

namespace MetaModule::NanoVG
{

static bool draws_own_pixels(rack::engine::Module *module) {
#if defined(__GNUC__) && !defined(__clang__)
	// See if the module overrides the functions that use the pixel buffer.
	// This uses a GCC extension, so for simulator we just assume it does not.
	// See https://gcc.gnu.org/onlinedocs/gcc/Bound-member-functions.html
	using rack::engine::Module;
	return (void *)(module->*(&Module::show_graphic_display)) != (void *)(&Module::show_graphic_display) ||
		   (void *)(module->*(&Module::draw_graphic_display)) != (void *)(&Module::draw_graphic_display);
#else
	return false;
#endif
}

std::shared_ptr<PathRenderer> show_bufferless_graphic_display(
	CoreProcessor *core_module, int display_id, unsigned width, unsigned height, lv_obj_t *canvas) {

	using rack::engine::Module;

	auto module = dynamic_cast<Module *>(core_module);
	if (!module || !width || !height || draws_own_pixels(module))
		return nullptr;

	auto widget = Module::Internal::find_widget(*module, display_id);
	if (!widget)
		return nullptr;

	auto px_per_3U = Module::Internal::calc_px_per_3U(*widget, width);
	auto vg = nvgCreateBufferlessContext(canvas, width, height, px_per_3U);
	if (!vg)
		return nullptr;

	module->internal->show_display(display_id, widget, vg);
	return nvgGetPathRenderer(vg);
}

} // namespace MetaModule::NanoVG
