# This is meant to be run from the parent dir of this Makefile:
# make -f tests/Makefile

TEST_DIR ?= tests
DOCTESTHEADER_DIR = $(TEST_DIR)
BUILDDIR = $(TEST_DIR)/build
RYMLDIR = lib/patch-serial/ryml/rapidyaml

TEST_SOURCES = $(TEST_DIR)/doctest.cc
TEST_SOURCES += $(wildcard $(TEST_DIR)/*_test.cc)
TEST_SOURCES += $(wildcard $(TEST_DIR)/*_test.cpp)
TEST_SOURCES += $(wildcard $(TEST_DIR)/*_tests.cc)
TEST_SOURCES += $(wildcard $(TEST_DIR)/*_tests.cpp)
TEST_SOURCES += $(wildcard $(TEST_DIR)/test_*.cc)
TEST_SOURCES += $(wildcard $(TEST_DIR)/test_*.cpp)
TEST_SOURCES += lib/patch-serial/yaml_to_patch.cc
TEST_SOURCES += lib/patch-serial/patch_to_yaml.cc
TEST_SOURCES += lib/patch-serial/ryml/ryml_serial.cc
TEST_SOURCES += lib/patch-serial/ryml/ryml_init.cc
TEST_SOURCES += $(wildcard $(RYMLDIR)/src/c4/yml/*.cpp)
TEST_SOURCES += $(wildcard $(RYMLDIR)/ext/c4core/src/c4/*.cpp)
TEST_SOURCES += src/fs/time_convert.cc
TEST_SOURCES += src/fs/helpers.cc
TEST_SOURCES += src/fs/syscall/fs_syscall_proxy.cc
TEST_SOURCES += src/fs/syscall/filesystem.cc
TEST_SOURCES += src/fs/syscall/filedesc_manager.cc
TEST_SOURCES += src/fs/fatfs/delete_node.cc
TEST_SOURCES += lib/fatfs/source/ff.c
TEST_SOURCES += lib/fatfs/source/ffunicode.c
TEST_SOURCES += src/user_settings/settings_parse.cc
TEST_SOURCES += src/user_settings/settings_serialize.cc
TEST_SOURCES += src/fw_update/hash/md5_hash.h
TEST_SOURCES += src/fw_update/hash/hash_processor.cc
TEST_SOURCES += lib/CoreModules/moduleFactory.cc
TEST_SOURCES += tests/resampler_tests.cc
TEST_SOURCES += vcv_plugin/export/src/resampler.cc
TEST_SOURCES += tests/stubs/plugin_module.cc
TEST_SOURCES += src/params/expanders.cc
TEST_SOURCES += src/usb/midi_jack_parse.cc
TEST_SOURCES += src/gui/elements/element_name.cc
TEST_SOURCES += src/gui/elements/panel_name.cc
TEST_SOURCES += src/gui/pages/module_view/element_layout.cc
TEST_SOURCES += coreproc_plugin/dsp/stream_resampler.cc
TEST_SOURCES += coreproc_plugin/dsp/block_resampler.cc
TEST_SOURCES += coreproc_plugin/wav/wav_file_stream.cc
TEST_SOURCES += $(TEST_DIR)/stubs/async_thread_control.cc
TEST_SOURCES += src/patch_play/rack_expanders.cc
TEST_SOURCES += src/patch_play/midi_connections.cc
TEST_SOURCES += src/patch_play/patch_player_balance.cc
TEST_SOURCES += src/patch_play/patch_player_cache.cc
TEST_SOURCES += src/patch_play/patch_player_catchup.cc
TEST_SOURCES += src/patch_play/patch_player_expanders.cc
TEST_SOURCES += src/patch_play/patch_player_load.cc
TEST_SOURCES += src/patch_play/patch_player_mappings.cc
TEST_SOURCES += src/patch_play/patch_player_modules.cc

CXXFLAGS = 	-Wall \
		 	-std=gnu++2b \
			-I$(DOCTESTHEADER_DIR) \
			-I$(TEST_DIR) \
			-I$(TEST_DIR)/stubs \
			-I../$(TEST_DIR)/stubs \
			-I../stubs \
			-I. \
			-I.. \
			-Isrc \
			-Isrc/medium \
			-Ilib \
			-Ilib/lvgl/lvgl \
			-Ilib/cpputil \
			-Ilib/patch-serial \
			-Ilib/patch-serial/ryml \
			-Ilib/patch-serial/ryml/rapidyaml/src \
			-Ilib/CoreModules \
			-Imetamodule-plugin-sdk/core-interface \
			-Imetamodule-plugin-sdk/rack-interface/include \
			-Imetamodule-plugin-sdk/rack-interface/dep/include \
			-I$(RYMLDIR)/src \
			-I$(RYMLDIR)/ext/c4core/src \
			-isystem $(TEST_DIR) \
			-DTESTPROJECT \
			-g3 -O0 \

$(BUILDDIR)/src/gui/elements/element_name.o: CXXFLAGS += -Wno-deprecated-enum-enum-conversion -Wno-deprecated-anon-enum-enum-conversion
$(BUILDDIR)/tests/auto_map_tests.o:          CXXFLAGS += -Wno-deprecated-enum-enum-conversion -Wno-deprecated-anon-enum-enum-conversion
$(BUILDDIR)/src/fs/helpers.o:               CXXFLAGS += -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
$(BUILDDIR)/tests/split_volume_tests.o:      CXXFLAGS += -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
$(BUILDDIR)/src/fs/syscall/fs_syscall_proxy.o: CXXFLAGS += -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
$(BUILDDIR)/tests/fs_syscall_proxy_tests.o:  CXXFLAGS += -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
$(BUILDDIR)/tests/filesystem_close_tests.o:  CXXFLAGS += -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
$(BUILDDIR)/src/fs/fatfs/delete_node.o:      CXXFLAGS += -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
# The SDK's dirent.h must be found before the host's, which defines a conflicting DIR
$(BUILDDIR)/src/fs/syscall/file%.o: CXXFLAGS := -Imetamodule-plugin-sdk/core-interface/filesystem $(CXXFLAGS) -Isrc/fs -Isrc/fs/fatfs -Ilib/fatfs/source
ifeq ($(shell uname),Darwin)
# macOS has other names for the POSIX timestamp fields of struct stat
$(BUILDDIR)/src/fs/syscall/filesystem.o: CXXFLAGS += -Dst_mtim=st_mtimespec -Dst_ctim=st_ctimespec -Dst_atim=st_atimespec
endif
$(BUILDDIR)/tests/fatfs_dir_clear_tests.o:    CXXFLAGS += -Isrc/fs/fatfs -Ilib/fatfs/source
$(BUILDDIR)/lib/fatfs/source/%.o:             CFLAGS += -Isrc/fs/fatfs -Ilib/fatfs/source -Wall -g -O0

### Boilerplate below here:

OBJECTS   = $(addprefix $(BUILDDIR)/, $(addsuffix .o, $(basename $(TEST_SOURCES))))
DEPDIR := $(BUILDDIR)
DEPFLAGS = -MT $@ -MD -MP -MF $(DEPDIR)/$(basename $<).d
TMPFILE = $(BUILDDIR)/runtests.out

.PHONY: all tests clean patches

all: patches tests

$(BUILDDIR)/tests/DualAtenCore_tests.o: CXXFLAGS += -Wno-missing-braces

$(BUILDDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(info Building $<)
	@$(CC) -c $(DEPFLAGS) $(CFLAGS) $< -o $@

$(BUILDDIR)/%.o: %.cc
	@mkdir -p $(dir $@)
	$(info Building $<)
	@$(CXX) -c $(DEPFLAGS) $(CXXFLAGS) $< -o $@

$(BUILDDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(info Building $<)
	@$(CXX) -c $(DEPFLAGS) $(CXXFLAGS) $< -o $@


tests: $(BUILDDIR)/runtests 
	@$(BUILDDIR)/runtests --out=$(TMPFILE) && echo "[√] Unit tests passed: $(notdir $(PWD))" || cat $(TMPFILE)

$(BUILDDIR)/runtests: $(OBJECTS)
	$(info Building $(BUILDDIR)/runtests) 
	@$(CXX) $(LDFLAGS) -o $@ $(OBJECTS)

clean:
	rm -rf $(BUILDDIR)

$(DEPDIR): ; @mkdir -p $@

DEPFILES := $(addprefix $(DEPDIR)/, $(addsuffix .d, $(basename $(TEST_SOURCES))))
$(DEPFILES):

include $(wildcard $(DEPFILES))

