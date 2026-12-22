#include "doctest.h"
#include "usb/device_cdc/console_args.hh"

using MetaModule::ConsoleArgs;

TEST_CASE("Console command line is split at spaces") {
	auto args = ConsoleArgs::split("load sdc:/MyPatch.yml");
	CHECK(args.count == 2);
	CHECK(args.v[0] == "load");
	CHECK(args.v[1] == "sdc:/MyPatch.yml");
	CHECK_FALSE(args.unterminated_quote);
}

TEST_CASE("Repeated, leading and trailing spaces make no empty words") {
	auto args = ConsoleArgs::split("  load   sdc:/a.yml  ");
	CHECK(args.count == 2);
	CHECK(args.v[0] == "load");
	CHECK(args.v[1] == "sdc:/a.yml");

	CHECK(ConsoleArgs::split("").count == 0);
	CHECK(ConsoleArgs::split("   ").count == 0);
}

TEST_CASE("Text in quotes is one word, without the quotes") {
	auto args = ConsoleArgs::split("load \"usb:/Ambient Gen.yml\"");
	CHECK(args.count == 2);
	CHECK(args.v[1] == "usb:/Ambient Gen.yml");
	CHECK_FALSE(args.unterminated_quote);

	// An unquoted path with spaces is several words
	CHECK(ConsoleArgs::split("load usb:/Ambient Gen.yml").count == 3);

	// Quoted words next to others
	args = ConsoleArgs::split("copy \"sdc:/a b.yml\" usb:/c.yml");
	CHECK(args.count == 3);
	CHECK(args.v[1] == "sdc:/a b.yml");
	CHECK(args.v[2] == "usb:/c.yml");

	// A closing quote ends the word, even with no space after it
	args = ConsoleArgs::split("load \"a\"b");
	CHECK(args.count == 3);
	CHECK(args.v[1] == "a");
	CHECK(args.v[2] == "b");

	// Empty quotes are an empty word
	args = ConsoleArgs::split("load \"\"");
	CHECK(args.count == 2);
	CHECK(args.v[1].empty());
}

TEST_CASE("A quote that is not closed takes the rest of the line") {
	auto args = ConsoleArgs::split("load \"usb:/Ambient Gen.yml");
	CHECK(args.unterminated_quote);
	CHECK(args.count == 2);
	CHECK(args.v[1] == "usb:/Ambient Gen.yml");
}

TEST_CASE("Words past the maximum are counted, not stored") {
	auto args = ConsoleArgs::split("a b c d e f");
	CHECK(args.count == 6);
	CHECK(args.v[ConsoleArgs::MaxArgs - 1] == "d");
}
