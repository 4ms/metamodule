#include "doctest.h"
#include "vcv_plugin/internal/nanovg_pixbuf_recorder.hh"
#include <array>

using MetaModule::NanoVG::PathRecorder;
using Path = PathRecorder::Path;
using Point = PathRecorder::Point;
using MetaModule::NanoVG::PixelArea;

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

namespace
{
Path make_fill(uint8_t red) {
	return {.type = Path::Type::Fill, .rgba = {red, 0, 0, 255}};
}

std::array<Point, 4> square(float x, float y, float size) {
	return {{{x, y}, {x + size, y}, {x + size, y + size}, {x, y + size}}};
}

void add_square(PathRecorder &rec, uint8_t red, float x, float y, float size) {
	auto pts = square(x, y, size);
	rec.add_path(make_fill(red), std::span<const Point>{pts});
}

void check_bounds(PathRecorder::Bounds const &b, float x1, float y1, float x2, float y2) {
	CHECK(b.x1 == doctest::Approx(x1));
	CHECK(b.y1 == doctest::Approx(y1));
	CHECK(b.x2 == doctest::Approx(x2));
	CHECK(b.y2 == doctest::Approx(y2));
}
} // namespace

TEST_CASE("PathRecorder: path bounds include stroke width and are limited by clip") {
	PathRecorder rec;
	std::array<Point, 2> line{{{10, 20}, {50, 20}}};

	rec.begin_frame();
	rec.add_path({.type = Path::Type::Stroke, .stroke_width = 10}, std::span<const Point>{line});
	check_bounds(rec.get_paths()[0].bounds, 2.9f, 12.9f, 57.1f, 27.1f);

	rec.add_path({.type = Path::Type::Stroke, .stroke_width = 10, .clip = PathRecorder::Rect{0, 15, 40, 100}},
				 std::span<const Point>{line});
	check_bounds(rec.get_paths()[1].bounds, 2.9f, 15.f, 40.f, 27.1f);

	// Entirely outside of the clip
	rec.add_path({.type = Path::Type::Stroke, .stroke_width = 10, .clip = PathRecorder::Rect{100, 100, 10, 10}},
				 std::span<const Point>{line});
	CHECK(rec.get_paths()[2].bounds.empty());
}

TEST_CASE("PathRecorder: only the area of changed paths is reported") {
	PathRecorder rec;

	auto draw = [&](float x, float y, uint8_t red) {
		rec.begin_frame();
		add_square(rec, 1, 0, 0, 100); // background
		add_square(rec, red, x, y, 10);
		add_square(rec, 3, 80, 80, 5); // foreground
		return rec.commit_frame();
	};

	CHECK(draw(20, 20, 2));
	check_bounds(rec.changed_bounds(), 0, 0, 100, 100);

	CHECK_FALSE(draw(20, 20, 2));
	CHECK(rec.changed_bounds().empty());

	SUBCASE("moving covers the old and new positions") {
		CHECK(draw(40, 25, 2));
		check_bounds(rec.changed_bounds(), 20, 20, 50, 35);
	}
	SUBCASE("changing color") {
		CHECK(draw(20, 20, 9));
		check_bounds(rec.changed_bounds(), 20, 20, 30, 30);
	}
	SUBCASE("removing a path") {
		rec.begin_frame();
		add_square(rec, 1, 0, 0, 100);
		add_square(rec, 3, 80, 80, 5);
		CHECK(rec.commit_frame());
		check_bounds(rec.changed_bounds(), 20, 20, 30, 30);
	}
	SUBCASE("swapping the order of two paths") {
		rec.begin_frame();
		add_square(rec, 1, 0, 0, 100);
		add_square(rec, 3, 80, 80, 5);
		add_square(rec, 2, 20, 20, 10);
		CHECK(rec.commit_frame());
		check_bounds(rec.changed_bounds(), 20, 20, 85, 85);
	}
}

TEST_CASE("PathRecorder: repeated identical paths") {
	PathRecorder rec;
	auto draw = [&](unsigned count) {
		rec.begin_frame();
		for (auto i = 0u; i < count; i++)
			add_square(rec, 1, 5, 5, 10);
		return rec.commit_frame();
	};
	CHECK(draw(3));
	CHECK_FALSE(draw(3));
	CHECK(draw(2));
	check_bounds(rec.changed_bounds(), 5, 5, 15, 15);
	CHECK(draw(4));
	check_bounds(rec.changed_bounds(), 5, 5, 15, 15);
}

TEST_CASE("PixelArea") {
	CHECK(PixelArea{}.empty());
	CHECK(PixelArea{}.width() == 0);
	CHECK(PixelArea::covering({}, 1.f).empty());

	auto a = PixelArea::covering({10, 20, 30, 40}, 0.5f);
	CHECK(a.x1 == 4);
	CHECK(a.y1 == 9);
	CHECK(a.x2 == 16);
	CHECK(a.y2 == 21);
	CHECK(a.width() == 13);

	CHECK(a.intersected({17, 0, 20, 100}).empty());
	CHECK(a.intersected({16, 0, 20, 100}).width() == 1);
	CHECK(a.united({}).width() == 13);
	CHECK(PixelArea{}.united(a).height() == 13);
	CHECK(a.united({0, 0, 1, 1}).x1 == 0);

	// Huge values don't overflow
	auto huge = PixelArea::covering({-1e30f, -1e30f, 1e30f, 1e30f}, 2.f).intersected({0, 0, 319, 239});
	CHECK(huge.width() == 320);
	CHECK(huge.height() == 240);
}
