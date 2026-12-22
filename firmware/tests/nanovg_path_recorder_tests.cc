#include "doctest.h"
#include "vcv_plugin/internal/nanovg_pixbuf_recorder.hh"
#include <array>

using MetaModule::NanoVG::PathRecorder;
using Path = PathRecorder::Path;
using Point = PathRecorder::Point;

namespace
{

constexpr std::array<Point, 3> Triangle{{{0, 0}, {10, 0}, {5, 8}}};

Path make_stroke() {
	return {
		.type = Path::Type::Stroke,
		.rgba = {10, 20, 30, 255},
		.stroke_width = 1.5f,
		.clip = PathRecorder::Rect{0, 0, 100, 50},
	};
}

bool draw_frame(PathRecorder &rec, Path path, std::span<const Point> pts) {
	rec.begin_frame();
	rec.add_path(path, pts);
	return rec.commit_frame();
}

} // namespace

TEST_CASE("PathRecorder: first frame is always a change, even if empty") {
	PathRecorder rec;
	rec.begin_frame();
	CHECK(rec.commit_frame());

	rec.begin_frame();
	CHECK_FALSE(rec.commit_frame());
}

TEST_CASE("PathRecorder: repeating a frame is not a change") {
	PathRecorder rec;
	CHECK(draw_frame(rec, make_stroke(), Triangle));
	CHECK_FALSE(draw_frame(rec, make_stroke(), Triangle));
	CHECK_FALSE(draw_frame(rec, make_stroke(), Triangle));
}

TEST_CASE("PathRecorder: each drawing parameter is detected as a change") {
	PathRecorder rec;
	draw_frame(rec, make_stroke(), Triangle);

	auto path = make_stroke();
	auto pts = Triangle;

	SUBCASE("type") {
		path.type = Path::Type::Fill;
	}
	SUBCASE("color") {
		path.rgba[2]++;
	}
	SUBCASE("alpha") {
		path.rgba[3]--;
	}
	SUBCASE("stroke width") {
		path.stroke_width = 1.6f;
	}
	SUBCASE("clip size") {
		path.clip->h = 49;
	}
	SUBCASE("no clip") {
		path.clip.reset();
	}
	SUBCASE("point x") {
		pts[1].x = 10.01f;
	}
	SUBCASE("point sign only") {
		pts[2].y = -pts[2].y;
	}
	SUBCASE("point order") {
		std::swap(pts[0], pts[1]);
	}

	CHECK(draw_frame(rec, path, pts));

	// Changing back is also a change
	CHECK(draw_frame(rec, make_stroke(), Triangle));
}

TEST_CASE("PathRecorder: adding, removing, and splitting paths are changes") {
	PathRecorder rec;
	draw_frame(rec, make_stroke(), Triangle);

	rec.begin_frame();
	rec.add_path(make_stroke(), std::span<const Point>{Triangle});
	rec.add_path(make_stroke(), std::span<const Point>{Triangle});
	CHECK(rec.commit_frame());

	// Same points as above, but divided differently
	std::array<Point, 4> first{Triangle[0], Triangle[1], Triangle[2], Triangle[0]};
	std::array<Point, 2> second{Triangle[1], Triangle[2]};
	rec.begin_frame();
	rec.add_path(make_stroke(), std::span<const Point>{first});
	rec.add_path(make_stroke(), std::span<const Point>{second});
	CHECK(rec.commit_frame());

	rec.begin_frame();
	CHECK(rec.commit_frame());
}

TEST_CASE("PathRecorder: paths are played back as recorded") {
	PathRecorder rec;
	std::array<Point, 2> line{{{1, 2}, {3, 4}}};

	rec.begin_frame();
	rec.add_path(make_stroke(), std::span<const Point>{Triangle});
	rec.add_path({.type = Path::Type::Fill, .rgba = {1, 2, 3, 4}}, std::span<const Point>{line});

	auto paths = rec.get_paths();
	REQUIRE(paths.size() == 2);

	CHECK(paths[0].type == Path::Type::Stroke);
	CHECK(paths[0].stroke_width == 1.5f);
	CHECK(paths[0].clip.has_value());
	CHECK(rec.get_points(paths[0]).size() == 3);

	CHECK(paths[1].type == Path::Type::Fill);
	CHECK(paths[1].rgba == std::array<uint8_t, 4>{1, 2, 3, 4});
	CHECK_FALSE(paths[1].clip.has_value());
	auto pts = rec.get_points(paths[1]);
	REQUIRE(pts.size() == 2);
	CHECK(pts[0].x == 1);
	CHECK(pts[1].y == 4);
}
