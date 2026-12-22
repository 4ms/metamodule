#pragma once
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace MetaModule::NanoVG
{

// Records the paths that a widget draws in one frame, and hashes them.
// This lets us know if the frame differs from the last one, before clearing or rasterizing any pixels.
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

	struct Path {
		enum class Type : uint32_t { Fill, Stroke };

		Type type{};
		std::array<uint8_t, 4> rgba{};
		float stroke_width{}; // ignored for Fill
		std::optional<Rect> clip{};
		size_t first_point{};
		size_t num_points{};
	};

	void begin_frame() {
		paths.clear();
		points.clear();
		hash = HashSeed;
	}

	// VertexT is any type with x and y members
	template<typename VertexT>
	void add_path(Path path, std::span<const VertexT> vertices) {
		path.first_point = points.size();
		path.num_points = vertices.size();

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
			mix(v.x);
			mix(v.y);
		}

		paths.push_back(path);
	}

	// Returns true if this frame differs from the last one that was committed (or if it's the first).
	bool commit_frame() {
		if (committed_hash == hash)
			return false;

		committed_hash = hash;
		return true;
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

	std::vector<Path> paths;
	std::vector<Point> points;
	uint64_t hash = HashSeed;
	std::optional<uint64_t> committed_hash{};
};

} // namespace MetaModule::NanoVG
