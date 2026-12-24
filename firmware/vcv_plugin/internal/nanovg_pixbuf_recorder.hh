#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace MetaModule::NanoVG
{

// Records the paths that a widget draws in one frame, and hashes them.
// This lets us know which area differs from the last frame, before rasterizing any pixels.
class PathRecorder {
public:
	struct Point {
		float x;
		float y;
	};

	struct Rect {
		float x;
		float y;
		float w;
		float h;
	};

	// Area covered by a path, or by several of them. Empty by default.
	struct Bounds {
		float x1 = std::numeric_limits<float>::max();
		float y1 = std::numeric_limits<float>::max();
		float x2 = std::numeric_limits<float>::lowest();
		float y2 = std::numeric_limits<float>::lowest();

		bool empty() const {
			return x1 > x2 || y1 > y2;
		}

		void add(Bounds const &other) {
			if (other.empty())
				return;
			x1 = std::min(x1, other.x1);
			y1 = std::min(y1, other.y1);
			x2 = std::max(x2, other.x2);
			y2 = std::max(y2, other.y2);
		}
	};

	struct Path {
		enum class Type : uint32_t { Fill, Stroke };

		Type type{};
		std::array<uint8_t, 4> rgba{};
		float stroke_width{}; // ignored for Fill
		std::optional<Rect> clip{};
		size_t first_point{};
		size_t num_points{};
		Bounds bounds{}; // calculated by add_path()
	};

	void begin_frame() {
		paths.clear();
		points.clear();
		path_ids.clear();
	}

	// VertexT is any type with x and y members
	template<typename VertexT>
	void add_path(Path path, std::span<const VertexT> vertices) {
		path.first_point = points.size();
		path.num_points = vertices.size();
		path.bounds = {};
		hash = HashSeed;

		mix(static_cast<uint32_t>(path.type));
		mix(std::bit_cast<uint32_t>(path.rgba));
		mix(path.stroke_width);
		mix(uint32_t{path.clip.has_value()});
		if (path.clip) {
			mix(path.clip->x);
			mix(path.clip->y);
			mix(path.clip->w);
			mix(path.clip->h);
		}
		mix(static_cast<uint32_t>(vertices.size()));

		for (auto const &v : vertices) {
			points.push_back({v.x, v.y});
			path.bounds.add({v.x, v.y, v.x, v.y});
			mix(v.x);
			mix(v.y);
		}

		if (path.type == Path::Type::Stroke && !path.bounds.empty()) {
			// Square caps on a diagonal line can extend past the endpoint by sqrt(2)/2 of the width
			auto margin = path.stroke_width * 0.71f;
			path.bounds.x1 -= margin;
			path.bounds.y1 -= margin;
			path.bounds.x2 += margin;
			path.bounds.y2 += margin;
		}
		if (path.clip) {
			path.bounds.x1 = std::max(path.bounds.x1, path.clip->x);
			path.bounds.y1 = std::max(path.bounds.y1, path.clip->y);
			path.bounds.x2 = std::min(path.bounds.x2, path.clip->x + path.clip->w);
			path.bounds.y2 = std::min(path.bounds.y2, path.clip->y + path.clip->h);
		}

		paths.push_back(path);
		path_ids.push_back({hash, path.bounds});
	}

	// Returns true if this frame differs from the last one that was committed (or if it's the first).
	bool commit_frame() {
		// Paths at the start and end of the list which are the same in both frames can be ignored:
		// they're drawn below or above everything that changed.
		auto [cur_first, prev_first] = std::ranges::mismatch(path_ids, committed_path_ids);
		auto cur = std::ranges::subrange(cur_first, path_ids.end());
		auto prev = std::ranges::subrange(prev_first, committed_path_ids.end());
		while (!cur.empty() && !prev.empty() && cur.back() == prev.back()) {
			cur = {cur.begin(), cur.end() - 1};
			prev = {prev.begin(), prev.end() - 1};
		}

		const bool changed = !has_committed || !cur.empty() || !prev.empty();

		changed_area = {};
		for (auto const &id : cur)
			changed_area.add(id.bounds);
		for (auto const &id : prev)
			changed_area.add(id.bounds);

		std::swap(path_ids, committed_path_ids);
		has_committed = true;
		return changed;
	}

	// The area which differs between the last two committed frames
	Bounds const &changed_bounds() const {
		return changed_area;
	}

	std::span<const Path> get_paths() const {
		return paths;
	}

	std::span<const Point> get_points(Path const &path) const {
		return std::span{points}.subspan(path.first_point, path.num_points);
	}

private:
	// FNV-1a, but on 32-bit words. The shift lets the high bits of a word affect the low bits of the hash.
	void mix(uint32_t word) {
		hash = (hash ^ word) * 0x100000001b3ULL;
		hash ^= hash >> 32;
	}

	void mix(float val) {
		mix(std::bit_cast<uint32_t>(val));
	}

	static constexpr uint64_t HashSeed = 0xcbf29ce484222325ULL;

	struct PathId {
		uint64_t hash;
		Bounds bounds;

		bool operator==(PathId const &other) const {
			return hash == other.hash;
		}
	};

	std::vector<Path> paths;
	std::vector<Point> points;
	uint64_t hash = HashSeed;

	std::vector<PathId> path_ids;
	std::vector<PathId> committed_path_ids;
	bool has_committed = false;
	Bounds changed_area;
};

// Area of whole pixels. The edges are inclusive, like lv_area_t. Empty by default.
struct PixelArea {
	int x1 = 0;
	int y1 = 0;
	int x2 = -1;
	int y2 = -1;

	// All pixels that might be touched when drawing something with the given bounds
	static PixelArea covering(PathRecorder::Bounds const &bounds, float scaling) {
		if (bounds.empty())
			return {};

		// Limit the range so that it can be safely converted to int
		auto to_px = [scaling](float val) {
			return std::clamp(val * scaling, -30000.f, 30000.f);
		};

		// Allow one extra pixel for rounding and anti-aliasing
		return {
			(int)std::floor(to_px(bounds.x1)) - 1,
			(int)std::floor(to_px(bounds.y1)) - 1,
			(int)std::ceil(to_px(bounds.x2)) + 1,
			(int)std::ceil(to_px(bounds.y2)) + 1,
		};
	}

	bool empty() const {
		return x1 > x2 || y1 > y2;
	}

	int width() const {
		return empty() ? 0 : x2 - x1 + 1;
	}

	int height() const {
		return empty() ? 0 : y2 - y1 + 1;
	}

	PixelArea intersected(PixelArea const &other) const {
		PixelArea a{std::max(x1, other.x1), std::max(y1, other.y1), std::min(x2, other.x2), std::min(y2, other.y2)};
		return a.empty() ? PixelArea{} : a;
	}

	PixelArea united(PixelArea const &other) const {
		if (empty())
			return other;
		if (other.empty())
			return *this;
		return {std::min(x1, other.x1), std::min(y1, other.y1), std::max(x2, other.x2), std::max(y2, other.y2)};
	}
};

} // namespace MetaModule::NanoVG
